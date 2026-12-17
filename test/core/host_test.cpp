#include "core/config.h"
#include "core/diagnostics.h"
#include "core/host.h"
#include "core/ipc.h"
#include "core/paths.h"
#include "core/plugin_abi.h"
#include "core/plugin_loader.h"
#include "core/results.h"
#include "core/selection.h"
#include "core/str.h"
#include "core/types.h"
#include "core/yaml_doc.h"
#include "test_privileged.h"
#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <mutex>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr int TEST_TIMEOUT_MS = 10000;

class TestSink final : public HostSink {
public:
    std::vector<std::string> events;
    u32 selection_changes = 0; // apart from events, which section tests compare in full

    void section_reset(u32 instance) override {
        this->events.push_back(fmt::format("reset {}", instance));
    }

    void section_changed(u32 instance, const section_change &change) override {
        this->events.push_back(fmt::format("changed {} from item {}", instance, change.first_new_item));
    }

    void instances_replaced() override {
        this->events.push_back("instances");
    }

    void host_diagnostics_changed() override {
        this->events.push_back("diagnostics");
    }

    void selection_changed() override {
        ++this->selection_changes;
    }

    void window_show() override {
        this->events.push_back("show");
    }

    void window_hide() override {
        this->events.push_back("hide");
    }

    void query_replaced(std::string_view query) override {
        this->events.push_back(fmt::format("query '{}'", query));
    }

    void prompt_changed() override {
        this->events.push_back("prompt");
    }

    void clipboard_copy(std::string_view text, bool sensitive, u32 clear_seconds) override {
        this->events.push_back(fmt::format("copy '{}' {} {}", text, sensitive, clear_seconds));
    }

    void quit_requested() override {
        this->events.push_back("quit");
    }
};

struct echo_state final {
    const kbl_host *host;
    kbl_instance *instance;
    u64 generation; // of the latest query
};

bool echo_create(const kbl_host *host, kbl_instance *instance, void **state) {
    *state = new (std::nothrow) echo_state{host, instance, 0};
    return *state != nullptr;
}

void echo_destroy(void *state) {
    delete static_cast<echo_state *>(state);
}

// one item per capture, keyed by its index
void echo_query(void *state, u64 generation, const kbl_match *match) {
    const echo_state *echo = static_cast<const echo_state *>(state);
    std::vector<std::string> keys;
    std::vector<kbl_item> items;
    keys.reserve(match->capture_count);
    for (u32 i = 0; i < match->capture_count; ++i) {
        keys.push_back(fmt::format("c{}", i));
    }
    for (u32 i = 0; i < match->capture_count; ++i) {
        kbl_item item{};
        item.key = str_from(keys[i]);
        item.title = match->captures[i];
        items.push_back(item);
    }
    echo->host->push_items(echo->instance, generation, items.data(), static_cast<u32>(items.size()));
}

u32 ignore_invoke(void *, kbl_str, kbl_str) {
    return KBL_INVOKE_HIDE;
}

kbl_plugin make_plugin(bool (*create)(const kbl_host *, kbl_instance *, void **)) {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("echo");
    plugin.create = create;
    plugin.destroy = echo_destroy;
    plugin.query = echo_query;
    plugin.invoke = ignore_invoke;
    return plugin;
}

const kbl_plugin ECHO_PLUGIN = make_plugin(echo_create);

const kbl_plugin REFUSE_PLUGIN = make_plugin(+[](const kbl_host *, kbl_instance *, void **) -> bool {
    return false;
});

// what the private directory probe saw during create
struct private_dir_view final {
    std::string path;
    bool existed = false;
    bool was_empty = false;
};

// written by the workers
std::mutex private_dirs_mutex;
std::vector<private_dir_view> private_dirs_seen;

bool dir_is_empty(const std::string &path) {
    std::vector<std::string> names;
    return test_list_dir(path, &names) && names.empty();
}

bool is_dir(const std::string &path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// records its private directory, then leaves a file in it
const kbl_plugin DIR_PLUGIN = make_plugin(+[](const kbl_host *host, kbl_instance *instance, void **state) -> bool {
    private_dir_view view;
    view.path = std::string{str_view(host->private_dir(instance))};
    view.existed = is_dir(view.path);
    view.was_empty = dir_is_empty(view.path);

    // Catch2 assertions are main thread only
    std::FILE *marker = std::fopen(paths_join(view.path, "marker").c_str(), "wb");
    if (marker != nullptr) {
        std::fclose(marker);
    }
    {
        const std::lock_guard<std::mutex> lock{private_dirs_mutex};
        private_dirs_seen.push_back(view);
    }
    return echo_create(host, instance, state);
});

kbl_action make_action(u32 kind, std::span<const kbl_str> args) {
    kbl_action action{};
    action.label = str_from("label");
    action.kind = kind;
    action.args = args.data();
    action.arg_count = static_cast<u32>(args.size());
    return action;
}

// reports a visible call as a diagnostic "<generation>: <keys>"
void report_visible(void *state, u64 generation, const kbl_str *keys, u32 count) {
    const echo_state *echo = static_cast<const echo_state *>(state);
    std::string report = fmt::format("{}:", generation);
    for (u32 i = 0; i < count; ++i) {
        report += fmt::format(" {}", str_view(keys[i]));
    }
    echo->host->diagnostic(echo->instance, generation, str_from(report));
}

// "<action id> <item key>" per invoke call, written by the worker
std::mutex act_invokes_mutex;
std::vector<std::string> act_invokes;

enum {
    ACT_COPY,
    ACT_SET_QUERY,
    ACT_KEEP,
    ACT_KEEP_RESULTS,
    ACT_HIDE,
    ACT_FOLLOW,
    ACT_SPAWN,
    ACT_FOLLOW_COPY,
    ACT_COUNT,
};

// one item "k" with an action of every kind
void act_query(void *state, u64 generation, const kbl_match *) {
    echo_state *act = static_cast<echo_state *>(state);
    act->generation = generation;
    const kbl_str copy_args[] = {str_from("secret")};
    const kbl_str query_args[] = {str_from("a next")};
    const kbl_str keep_args[] = {str_from("keep")};
    const kbl_str keep_results_args[] = {str_from("keep_results")};
    const kbl_str hide_args[] = {str_from("hide")};
    const kbl_str follow_args[] = {str_from("follow")};
    const kbl_str follow_copy_args[] = {str_from("follow_copy")};
    // runs in the host's home, the scratch root
    const kbl_str spawn_args[] = {str_from("/bin/sh"), str_from("-c"), str_from(": > spawned")};

    kbl_action actions[ACT_COUNT];
    actions[ACT_COPY] = make_action(KBL_ACTION_COPY, copy_args);
    actions[ACT_COPY].flags = KBL_ACTION_SENSITIVE;
    actions[ACT_SET_QUERY] = make_action(KBL_ACTION_SET_QUERY, query_args);
    actions[ACT_KEEP] = make_action(KBL_ACTION_INVOKE, keep_args);
    actions[ACT_KEEP_RESULTS] = make_action(KBL_ACTION_INVOKE, keep_results_args);
    actions[ACT_HIDE] = make_action(KBL_ACTION_INVOKE, hide_args);
    actions[ACT_FOLLOW] = make_action(KBL_ACTION_INVOKE, follow_args);
    actions[ACT_SPAWN] = make_action(KBL_ACTION_SPAWN, spawn_args);
    actions[ACT_FOLLOW_COPY] = make_action(KBL_ACTION_INVOKE, follow_copy_args);

    kbl_item item{};
    item.key = str_from("k");
    item.title = str_from("title");
    item.completion = str_from("completed");
    item.actions = actions;
    item.action_count = ACT_COUNT;
    act->host->push_items(act->instance, generation, &item, 1);
}

u32 act_invoke(void *state, kbl_str action_id, kbl_str item_key) {
    const echo_state *act = static_cast<const echo_state *>(state);
    const std::string_view id = str_view(action_id);
    {
        const std::lock_guard<std::mutex> lock{act_invokes_mutex};
        act_invokes.push_back(fmt::format("{} {}", id, str_view(item_key)));
    }
    act->host->diagnostic(act->instance, act->generation, str_from("invoked"));
    if (id == "follow") {
        const kbl_str args[] = {str_from("followed")};
        const kbl_action action = make_action(KBL_ACTION_SET_QUERY, args);
        act->host->follow_up(act->instance, &action);
        // ignored in favor of the follow-up
        return KBL_INVOKE_KEEP_SHOWN;
    }
    if (id == "follow_copy") {
        const kbl_str args[] = {str_from("followed")};
        const kbl_action action = make_action(KBL_ACTION_COPY, args);
        act->host->follow_up(act->instance, &action);
        // replaces the hide of the copy
        return KBL_INVOKE_KEEP_RESULTS;
    }
    if (id == "keep") {
        return KBL_INVOKE_KEEP_SHOWN;
    }
    return id == "keep_results" ? KBL_INVOKE_KEEP_RESULTS : KBL_INVOKE_HIDE;
}

kbl_plugin make_act_plugin() {
    kbl_plugin plugin = make_plugin(echo_create);
    plugin.query = act_query;
    plugin.invoke = act_invoke;
    plugin.visible = report_visible;
    return plugin;
}

const kbl_plugin ACT_PLUGIN = make_act_plugin();

kbl_plugin make_visible_plugin() {
    kbl_plugin plugin = make_plugin(echo_create);
    plugin.visible = report_visible;
    return plugin;
}

const kbl_plugin VISIBLE_PLUGIN = make_visible_plugin();

// one item per preferred language, titled with its tag
void lang_query(void *state, u64 generation, const kbl_match *) {
    const echo_state *lang = static_cast<const echo_state *>(state);
    std::vector<std::string> keys;
    std::vector<kbl_str> tags;
    kbl_str tag{};
    for (u32 i = 0; i < 8 && lang->host->language(lang->instance, i, &tag); ++i) {
        keys.push_back(fmt::format("l{}", i));
        tags.push_back(tag);
    }
    std::vector<kbl_item> items(tags.size());
    for (std::size_t i = 0; i < tags.size(); ++i) {
        items[i].key = str_from(keys[i]);
        items[i].title = tags[i];
    }
    lang->host->push_items(lang->instance, generation, items.data(), static_cast<u32>(items.size()));
}

kbl_plugin make_lang_plugin() {
    kbl_plugin plugin = make_plugin(echo_create);
    plugin.query = lang_query;
    return plugin;
}

const kbl_plugin LANG_PLUGIN = make_lang_plugin();

// "<action id> <item key> <input>" per submit call, written by the worker
std::mutex prompt_submits_mutex;
std::vector<std::string> prompt_submits;

// a locked item "k" with a prompt action, then a plain item "p"
void prompt_query(void *state, u64 generation, const kbl_match *) {
    echo_state *p = static_cast<echo_state *>(state);
    p->generation = generation;
    const kbl_str prompt_args[] = {str_from("unlock"), str_from("Passphrase")};
    const kbl_action prompt = make_action(KBL_ACTION_PROMPT, prompt_args);
    kbl_item items[2] = {};
    items[0].key = str_from("k");
    items[0].title = str_from("locked");
    items[0].actions = &prompt;
    items[0].action_count = 1;
    items[1].key = str_from("p");
    items[1].title = str_from("plain");
    p->host->push_items(p->instance, generation, items, 2);
}

u32 prompt_submit(void *state, kbl_str action_id, kbl_str item_key, kbl_str input) {
    const echo_state *p = static_cast<const echo_state *>(state);
    const bool terminated = input.ptr != nullptr && input.ptr[input.len] == '\0';
    {
        const std::lock_guard<std::mutex> lock{prompt_submits_mutex};
        prompt_submits.push_back(
            fmt::format(
                "{} {} {}{}", str_view(action_id), str_view(item_key), str_view(input),
                terminated ? "" : " (unterminated)"));
    }
    p->host->diagnostic(p->instance, p->generation, str_from("submitted"));
    return KBL_INVOKE_KEEP_RESULTS;
}

kbl_plugin make_prompt_plugin(bool submit) {
    kbl_plugin plugin = make_plugin(echo_create);
    plugin.query = prompt_query;
    plugin.submit = submit ? prompt_submit : nullptr;
    return plugin;
}

const kbl_plugin PROMPT_PLUGIN = make_prompt_plugin(true);
const kbl_plugin NO_SUBMIT_PLUGIN = make_prompt_plugin(false);

// "test" stands behind the privileged claim of the same name
const std::vector<host_static_plugin> STATIC_PLUGINS = {
    {"echo", &ECHO_PLUGIN},
    {"visible", &VISIBLE_PLUGIN},
    {"refuse", &REFUSE_PLUGIN},
    {"dir", &DIR_PLUGIN},
    {"act", &ACT_PLUGIN},
    {"lang", &LANG_PLUGIN},
    {"prompt", &PROMPT_PLUGIN},
    {"no_submit", &NO_SUBMIT_PLUGIN},
    {"test", &ECHO_PLUGIN},
};

void add_test_plugins(host_params *params) {
    params->privileged = test_privileged_table();
    params->static_plugins = STATIC_PLUGINS;
}

host_paths scratch_paths(const std::string &root) {
    host_paths paths;
    paths.home = root;
    paths.runtime_dir = paths_join(root, "run");
    paths.lock_file = paths_join(paths.runtime_dir, "lock");
    paths.socket_file = paths_join(paths.runtime_dir, "socket");
    paths.config_dir = paths_join(root, "config");
    paths.config_file = paths_join(paths.config_dir, "config.yaml");
    paths.temporary_root = paths_join(root, "tmp");
    paths.instances_dir = paths_join(paths.temporary_root, "instances");
    paths.cache_root = paths_join(root, "cache");
    return paths;
}

config_trigger make_trigger(trigger_match match, std::string pattern) {
    config_trigger trigger;
    trigger.match = match;
    trigger.pattern = std::move(pattern);
    return trigger;
}

config_instance make_instance(std::string name, std::string plugin, std::vector<config_trigger> triggers) {
    config_instance instance;
    instance.title = fmt::format("{} title", name);
    instance.name = std::move(name);
    instance.plugin = std::move(plugin);
    instance.triggers = std::move(triggers);
    return instance;
}

config_instance echo_any(std::string name) {
    return make_instance(std::move(name), "echo", {make_trigger(trigger_match::any, "")});
}

host_ptr start_host(const test_scratch_dir &scratch, config cfg, TestSink *sink) {
    host_params params;
    params.paths = scratch_paths(scratch.path);
    params.cfg = std::move(cfg);
    add_test_plugins(&params);
    params.sink = sink;
    std::string error;
    host_ptr h = host_create(std::move(params), &error);
    REQUIRE(h != nullptr);
    return h;
}

bool wake_readable(const host *h, int timeout_ms) {
    pollfd fd{host_wake_fd(h), POLLIN, 0};
    return ::poll(&fd, 1, timeout_ms) > 0;
}

// runs the wake handler until pred holds
template<typename Pred>
bool pump(host *h, Pred pred) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds{TEST_TIMEOUT_MS};
    while (!pred()) {
        const auto left =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0 || !wake_readable(h, static_cast<int>(left.count()))) {
            return pred();
        }
        host_on_wake(h);
    }
    return true;
}

std::vector<std::string> titles(const host *h, u32 instance) {
    std::vector<std::string> out;
    for (const result_item &item : host_section(h, instance).items) {
        out.push_back(item.title);
    }
    return out;
}

std::vector<std::string> diagnostics(const host *h) {
    const std::span<const std::string> list = host_diagnostics(h);
    return {list.begin(), list.end()};
}

} // namespace

TEST_CASE("host: diagnostics header", "[host]") {
    CHECK(diagnostics_header(1) == "1 problem");
    CHECK(diagnostics_header(2) == "2 problems");
}

TEST_CASE("host: configuration errors start no instance", "[host]") {
    const test_scratch_dir scratch;
    TestSink sink;
    host_params params;
    params.paths = scratch_paths(scratch.path);
    params.cfg.instances.push_back(echo_any("ignored"));
    params.config_errors = {"config.yaml:3: first", "config.yaml:9: second"};
    params.sink = &sink;
    std::string error;
    const host_ptr h = host_create(std::move(params), &error);
    REQUIRE(h != nullptr);

    CHECK(host_instance_count(h.get()) == 0);
    CHECK(diagnostics(h.get()) == std::vector<std::string>{"config.yaml:3: first", "config.yaml:9: second"});
    host_set_query(h.get(), "anything");
    CHECK(sink.events.empty());
}

TEST_CASE("host: load failures become host diagnostics, the rest still load", "[host]") {
    const test_scratch_dir scratch;
    TestSink sink;
    config cfg;
    cfg.instances = {
        make_instance("missing", "nolib", {make_trigger(trigger_match::any, "")}),
        make_instance("unknown", "builtin.nope", {make_trigger(trigger_match::any, "")}),
        make_instance("refused", "refuse", {make_trigger(trigger_match::any, "")}),
        echo_any("echo"),
    };
    host_ptr h = start_host(scratch, std::move(cfg), &sink);

    CHECK(host_instance_count(h.get()) == 4);
    CHECK(
        diagnostics(h.get()) == std::vector<std::string>{
                                    "instance missing: " + plugin_file_name("nolib") + " not found in plugin_paths",
                                    "instance unknown: unknown builtin 'builtin.nope', builtin takes its "
                                    "commands as settings",
                                });

    REQUIRE(pump(h.get(), [&h] {
        return host_diagnostics(h.get()).size() == 3;
    }));
    CHECK(diagnostics(h.get())[2] == "instance refused: create failed");
    CHECK(sink.events == std::vector<std::string>{"diagnostics"});

    host_set_query(h.get(), "q");
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 3).items.empty();
    }));
    CHECK(titles(h.get(), 3) == std::vector<std::string>{"q"});
    CHECK(host_section(h.get(), 2).generation == 0);
}

TEST_CASE("host: routing and generations", "[host]") {
    const test_scratch_dir scratch;
    TestSink sink;
    config cfg;
    cfg.instances = {
        make_instance("a", "echo", {make_trigger(trigger_match::prefix, "a ")}),
        make_instance(
            "b", "echo",
            {make_trigger(trigger_match::prefix, "x"), make_trigger(trigger_match::regex, "b (\\w+)(-)?")}),
        echo_any("rest"),
    };
    host_ptr h = start_host(scratch, std::move(cfg), &sink);
    CHECK(host_instance_title(h.get(), 1) == "b title");

    host_set_query(h.get(), "a foo");
    REQUIRE(pump(h.get(), [&h] {
        return host_section(h.get(), 0).items.size() == 2 && host_section(h.get(), 2).items.size() == 1;
    }));
    CHECK(titles(h.get(), 0) == std::vector<std::string>{"a foo", "foo"});
    CHECK(host_section(h.get(), 0).generation == 1);
    CHECK(host_section(h.get(), 1).generation == 0);
    CHECK(sink.events.size() == 2);

    sink.events.clear();
    host_set_query(h.get(), "b bar");
    // cleared at once, before any update of the new generation arrives
    CHECK(sink.events == std::vector<std::string>{"reset 0", "reset 2"});
    CHECK(host_section(h.get(), 0).generation == 0);
    CHECK(host_section(h.get(), 1).generation == 2);
    CHECK(host_section(h.get(), 2).generation == 2);

    REQUIRE(pump(h.get(), [&h] {
        return host_section(h.get(), 1).items.size() == 2 && host_section(h.get(), 2).items.size() == 1;
    }));
    // the unset group reaches the plugin as an empty capture, and an empty title drops the item
    CHECK(titles(h.get(), 1) == std::vector<std::string>{"b bar", "bar"});

    sink.events.clear();
    host_set_query(h.get(), "b bar");
    CHECK(sink.events.empty());
    CHECK(host_section(h.get(), 1).generation == 2);

    host_set_query(h.get(), "");
    CHECK(sink.events == std::vector<std::string>{"reset 1", "reset 2"});
    for (u32 i = 0; i < host_instance_count(h.get()); ++i) {
        CHECK(host_section(h.get(), i).generation == 0);
    }
}

TEST_CASE("host: visibility hints carry changed key sets of the current generation", "[host]") {
    const test_scratch_dir scratch;
    TestSink sink;
    config cfg;
    cfg.instances = {
        make_instance("v", "visible", {make_trigger(trigger_match::regex, "(\\w) (\\w)")}),
    };
    host_ptr h = start_host(scratch, std::move(cfg), &sink);
    const section &results = host_section(h.get(), 0);
    const auto reports = [&results](std::size_t count) {
        return results.diagnostics.size() == count;
    };

    host_set_query(h.get(), "a b");
    REQUIRE(pump(h.get(), [&results] {
        return results.items.size() == 3;
    }));

    // display order, indices past the section left out
    const u32 first[] = {2, 0, 7};
    host_visible(h.get(), 0, first);
    REQUIRE(pump(h.get(), [&] {
        return reports(1);
    }));
    const u32 next[] = {0};
    host_visible(h.get(), 0, first);
    host_visible(h.get(), 0, next);
    REQUIRE(pump(h.get(), [&] {
        return reports(2);
    }));
    CHECK(results.diagnostics == std::vector<std::string>{"1: c2 c0", "1: c0"});

    // the same set again for a new generation
    host_set_query(h.get(), "c d");
    REQUIRE(pump(h.get(), [&results] {
        return results.items.size() == 3;
    }));
    host_visible(h.get(), 0, next);
    REQUIRE(pump(h.get(), [&] {
        return reports(1);
    }));
    CHECK(results.diagnostics == std::vector<std::string>{"2: c0"});
}

TEST_CASE("host: selection follows generations and navigation", "[host]") {
    const test_scratch_dir scratch;
    TestSink sink;
    config cfg;
    cfg.instances = {
        make_instance("a", "echo", {make_trigger(trigger_match::prefix, "a ")}),
        make_instance("b", "echo", {make_trigger(trigger_match::prefix, "b ")}),
        echo_any("rest"),
    };
    host_ptr h = start_host(scratch, std::move(cfg), &sink);
    CHECK_FALSE(host_selection(h.get()).active);

    host_set_query(h.get(), "a x");
    REQUIRE(pump(h.get(), [&h] {
        return host_section(h.get(), 0).items.size() == 2 && host_section(h.get(), 2).items.size() == 1;
    }));
    const selection &selected = host_selection(h.get());
    CHECK(selected.active);
    CHECK(selected.instance == 0);
    CHECK(selected.item == 0);
    // the sections may arrive in either order, each moving the automatic selection
    REQUIRE(sink.selection_changes >= 1);
    sink.selection_changes = 0;

    CHECK(host_navigate(h.get(), selection_move::down, 1));
    CHECK(host_navigate(h.get(), selection_move::down, 1));
    CHECK(selected.instance == 2);
    CHECK(sink.selection_changes == 2);

    // at the end, the key is still taken but nothing moves
    CHECK(host_navigate(h.get(), selection_move::down, 1));
    CHECK_FALSE(host_navigate(h.get(), selection_move::left, 1));
    CHECK(sink.selection_changes == 2);

    CHECK_FALSE(host_select(h.get(), 1, 0));
    CHECK(host_select(h.get(), 0, 1));
    CHECK(selected.item == 1);
    CHECK(sink.selection_changes == 3);

    host_set_query(h.get(), "b y");
    CHECK_FALSE(selected.active);
    CHECK(sink.selection_changes == 4);
    REQUIRE(pump(h.get(), [&h] {
        return host_section(h.get(), 1).items.size() == 2 && host_section(h.get(), 2).items.size() == 1;
    }));
    CHECK(selected.active);
    CHECK(selected.instance == 1);
    CHECK(selected.item == 0);
}

namespace {

// sends command from another thread while this one runs the host
ipc_client_status send_command(host *h, const std::string &socket, ipc_command command, std::vector<std::string> *out) {
    std::atomic<bool> done{false};
    ipc_client_status status = ipc_client_status::failed;
    std::thread client{[&] {
        status = ipc_client_send(socket, command, out);
        done.store(true);
    }};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds{TEST_TIMEOUT_MS};
    while (!done.load() && std::chrono::steady_clock::now() < deadline) {
        if (wake_readable(h, 10)) {
            host_on_wake(h);
        }
    }
    client.join();
    return status;
}

} // namespace

TEST_CASE("host: IPC commands", "[host]") {
    const test_scratch_dir scratch;
    const host_paths paths = scratch_paths(scratch.path);
    std::string error;
    REQUIRE(paths_make_dirs(paths.runtime_dir, &error));

    TestSink sink;
    host_params params;
    params.paths = paths;
    params.sink = &sink;
    params.serve_ipc = true;
    host_ptr h = host_create(std::move(params), &error);
    REQUIRE(h != nullptr);
    CHECK_FALSE(host_shown(h.get()));

    std::vector<std::string> diagnostics;
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::show, &diagnostics) == ipc_client_status::ok);
    CHECK(host_shown(h.get()));
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::show, &diagnostics) == ipc_client_status::ok);
    CHECK(sink.events == std::vector<std::string>{"show"});

    // the window changed without the host, such as on a window manager close, and the sink isn't
    // asked to repeat it
    host_window_visible(h.get(), false);
    host_window_visible(h.get(), false);
    CHECK_FALSE(host_shown(h.get()));
    host_set_query(h.get(), "typed");
    host_window_visible(h.get(), true);
    CHECK(host_shown(h.get()));
    CHECK(sink.events == std::vector<std::string>{"show", "query ''"});
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::toggle, &diagnostics) == ipc_client_status::ok);
    CHECK_FALSE(host_shown(h.get()));
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::toggle, &diagnostics) == ipc_client_status::ok);
    CHECK(host_shown(h.get()));
    CHECK(sink.events == std::vector<std::string>{"show", "query ''", "hide", "show"});
    sink.events.clear();

    // hiding clears the query, and so does showing for a query set while hidden
    host_set_query(h.get(), "typed");
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::toggle, &diagnostics) == ipc_client_status::ok);
    CHECK_FALSE(host_shown(h.get()));
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::hide, &diagnostics) == ipc_client_status::ok);
    host_set_query(h.get(), "again");
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::toggle, &diagnostics) == ipc_client_status::ok);
    CHECK(sink.events == std::vector<std::string>{"hide", "query ''", "query ''", "show"});

    sink.events.clear();
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::quit, &diagnostics) == ipc_client_status::ok);
    CHECK(sink.events == std::vector<std::string>{"quit"});

    h.reset();
    CHECK(::access(paths.socket_file.c_str(), F_OK) != 0);
}

namespace {

bool has_event(const TestSink &sink, std::string_view event) {
    return std::find(sink.events.begin(), sink.events.end(), event) != sink.events.end();
}

std::vector<std::string> take_act_invokes() {
    const std::lock_guard<std::mutex> lock{act_invokes_mutex};
    std::vector<std::string> out = std::move(act_invokes);
    act_invokes.clear();
    return out;
}

// shows the window the way the UI reports it and waits for the selected item of a fresh query
void show_with_item(host *h, std::string_view query) {
    host_window_visible(h, true);
    host_set_query(h, query);
    REQUIRE(pump(h, [h] {
        return !host_section(h, 0).items.empty() && host_selection(h).active;
    }));
}

} // namespace

TEST_CASE("host: activation runs every action kind", "[host]") {
    const test_scratch_dir scratch;
    TestSink sink;
    config cfg;
    cfg.sensitive_clear_seconds = 7;
    cfg.instances = {make_instance("act", "act", {make_trigger(trigger_match::any, "")})};
    host_ptr h = start_host(scratch, std::move(cfg), &sink);
    take_act_invokes();

    CHECK_FALSE(host_activate(h.get(), ACT_COPY));
    CHECK_FALSE(host_complete(h.get()));
    show_with_item(h.get(), "q");
    CHECK_FALSE(host_activate(h.get(), ACT_COUNT));
    sink.events.clear();

    SECTION("copy hides and clears the query") {
        CHECK(host_activate(h.get(), ACT_COPY));
        CHECK(sink.events == std::vector<std::string>{"copy 'secret' true 7", "hide", "reset 0", "query ''"});
        CHECK_FALSE(host_shown(h.get()));
    }

    SECTION("set_query keeps the window shown") {
        CHECK(host_activate(h.get(), ACT_SET_QUERY));
        CHECK(sink.events == std::vector<std::string>{"reset 0", "query 'a next'"});
        CHECK(host_shown(h.get()));
        CHECK(host_section(h.get(), 0).generation == 2);
    }

    SECTION("a completion replaces the query like set_query") {
        CHECK(host_complete(h.get()));
        CHECK(sink.events == std::vector<std::string>{"reset 0", "query 'completed'"});
        CHECK(host_shown(h.get()));
    }

    SECTION("a completion equal to the query re-runs it") {
        CHECK(host_complete(h.get()));
        REQUIRE(pump(h.get(), [&h] {
            return !host_section(h.get(), 0).items.empty() && host_selection(h.get()).active;
        }));
        sink.events.clear();
        CHECK(host_complete(h.get()));
        CHECK(sink.events == std::vector<std::string>{"reset 0", "query 'completed'"});
        CHECK(host_section(h.get(), 0).generation == 3);
    }

    SECTION("invoke with keep shown re-runs the unchanged query") {
        CHECK(host_activate(h.get(), ACT_KEEP));
        REQUIRE(pump(h.get(), [&h] {
            return host_section(h.get(), 0).generation == 2 && !host_section(h.get(), 0).items.empty();
        }));
        CHECK(host_shown(h.get()));
        CHECK_FALSE(has_event(sink, "query 'q'"));
        CHECK(take_act_invokes() == std::vector<std::string>{"keep k"});
    }

    SECTION("invoke with keep results resumes the generation, shows its diagnostics and repeats the visible items") {
        const u32 shown_items[] = {0};
        host_visible(h.get(), 0, shown_items);
        REQUIRE(pump(h.get(), [&h] {
            return host_section(h.get(), 0).diagnostics.size() == 1;
        }));
        const selection before = host_selection(h.get());
        sink.events.clear();

        CHECK(host_activate(h.get(), ACT_KEEP_RESULTS));
        // the repeated hint is reported into the section only once the generation is open again
        REQUIRE(pump(h.get(), [&h] {
            return host_section(h.get(), 0).diagnostics.size() == 3;
        }));
        CHECK(host_shown(h.get()));
        CHECK(host_section(h.get(), 0).generation == 1);
        CHECK(host_section(h.get(), 0).diagnostics == std::vector<std::string>{"1: k", "invoked", "1: k"});
        CHECK(host_section(h.get(), 0).items.size() == 1);
        CHECK(selection_same_position(before, host_selection(h.get())));
        CHECK_FALSE(has_event(sink, "reset 0"));
        CHECK(take_act_invokes() == std::vector<std::string>{"keep_results k"});
    }

    SECTION("invoke with hide") {
        CHECK(host_activate(h.get(), ACT_HIDE));
        REQUIRE(pump(h.get(), [&h] {
            return !host_shown(h.get());
        }));
        CHECK(sink.events == std::vector<std::string>{"hide", "reset 0", "query ''"});
        CHECK(take_act_invokes() == std::vector<std::string>{"hide k"});
    }

    SECTION("keep results replaces the hide of a copy follow-up") {
        CHECK(host_activate(h.get(), ACT_FOLLOW_COPY));
        REQUIRE(pump(h.get(), [&h] {
            return host_section(h.get(), 0).diagnostics == std::vector<std::string>{"invoked"};
        }));
        CHECK(has_event(sink, "copy 'followed' false 7"));
        CHECK_FALSE(has_event(sink, "hide"));
        CHECK(host_shown(h.get()));
        CHECK(host_section(h.get(), 0).generation == 1);
        CHECK(take_act_invokes() == std::vector<std::string>{"follow_copy k"});
    }

    SECTION("a set_query follow-up replaces the disposition") {
        CHECK(host_activate(h.get(), ACT_FOLLOW));
        REQUIRE(pump(h.get(), [&sink] {
            return has_event(sink, "query 'followed'");
        }));
        CHECK(host_shown(h.get()));
        CHECK(host_section(h.get(), 0).generation == 2);
        CHECK(take_act_invokes() == std::vector<std::string>{"follow k"});
    }

    SECTION("spawn starts the process in home and hides") {
        CHECK(host_activate(h.get(), ACT_SPAWN));
        CHECK_FALSE(host_shown(h.get()));
        CHECK(test_wait_for_file(paths_join(scratch.path, "spawned"), TEST_TIMEOUT_MS));
    }
}

namespace {

std::vector<std::string> take_prompt_submits() {
    const std::lock_guard<std::mutex> lock{prompt_submits_mutex};
    std::vector<std::string> out = std::move(prompt_submits);
    prompt_submits.clear();
    return out;
}

// opens the prompt of item "k", the selected one, submits input and waits for the plugin's report
void submit_prompt(host *h, std::string_view input) {
    REQUIRE(host_activate(h, 0));
    host_prompt_input(h, input);
    REQUIRE(host_prompt_submit(h));
    REQUIRE(pump(h, [h] {
        const std::vector<std::string> &reports = host_section(h, 0).diagnostics;
        return std::find(reports.begin(), reports.end(), "submitted") != reports.end();
    }));
}

} // namespace

TEST_CASE("host: prompt mode keeps its input away from the query and submits it", "[host]") {
    const test_scratch_dir scratch;
    TestSink sink;
    config cfg;
    cfg.instances = {
        make_instance("prompt", "prompt", {make_trigger(trigger_match::any, "")}),
        echo_any("echo"),
    };
    host_ptr h = start_host(scratch, std::move(cfg), &sink);
    take_prompt_submits();
    show_with_item(h.get(), "q");
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 1).items.empty();
    }));
    const u64 generation = host_section(h.get(), 0).generation;
    sink.events.clear();

    CHECK(host_activate(h.get(), 0));
    CHECK(sink.events == std::vector<std::string>{"prompt"});
    u32 instance = 1;
    std::string_view text;
    REQUIRE(host_prompt(h.get(), &instance, &text));
    CHECK(instance == 0);
    CHECK(text == "Passphrase");

    // neither the input nor an edit that would reach the query starts a generation
    host_prompt_input(h.get(), "s3cret");
    host_set_query(h.get(), "s3cret");
    CHECK(host_section(h.get(), 0).generation == generation);
    CHECK(host_section(h.get(), 1).generation == generation);
    CHECK(titles(h.get(), 1) == std::vector<std::string>{"q"});
    CHECK_FALSE(host_activate(h.get(), 0));
    CHECK(sink.events == std::vector<std::string>{"prompt"});

    SECTION("Enter submits the input and shows the query again") {
        CHECK(host_prompt_submit(h.get()));
        CHECK(sink.events == std::vector<std::string>{"prompt", "prompt", "query 'q'"});
        CHECK_FALSE(host_prompt(h.get(), &instance, &text));
        REQUIRE(pump(h.get(), [&h] {
            return host_section(h.get(), 0).diagnostics.size() == 1;
        }));
        CHECK(take_prompt_submits() == std::vector<std::string>{"unlock k s3cret"});
        // keep results resumed the generation the submit canceled
        CHECK(host_section(h.get(), 0).generation == generation);
        CHECK(titles(h.get(), 0) == std::vector<std::string>{"locked", "plain"});
    }

    SECTION("Esc restores the query and section without a submit") {
        CHECK(host_prompt_cancel(h.get()));
        CHECK_FALSE(host_prompt_cancel(h.get()));
        CHECK(sink.events == std::vector<std::string>{"prompt", "prompt", "query 'q'"});
        CHECK(host_section(h.get(), 0).generation == generation);
        CHECK(titles(h.get(), 0) == std::vector<std::string>{"locked", "plain"});

        // the worker runs calls in order, the canceled input would have arrived first
        submit_prompt(h.get(), "");
        CHECK(take_prompt_submits() == std::vector<std::string>{"unlock k "});
    }

    SECTION("hiding leaves prompt mode without a submit and clears the query") {
        host_window_visible(h.get(), false);
        CHECK_FALSE(host_prompt(h.get(), &instance, &text));
        REQUIRE(sink.events.size() >= 4);
        CHECK(
            std::vector<std::string>(sink.events.begin(), sink.events.begin() + 3) ==
            std::vector<std::string>{"prompt", "prompt", "query 'q'"});
        CHECK(sink.events.back() == "query ''");

        show_with_item(h.get(), "q");
        submit_prompt(h.get(), "after");
        CHECK(take_prompt_submits() == std::vector<std::string>{"unlock k after"});
    }
}

TEST_CASE("host: a prompt item from a plugin without submit is dropped", "[host]") {
    const test_scratch_dir scratch;
    TestSink sink;
    config cfg;
    cfg.instances = {make_instance("no_submit", "no_submit", {make_trigger(trigger_match::any, "")})};
    host_ptr h = start_host(scratch, std::move(cfg), &sink);

    host_set_query(h.get(), "q");
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 0).items.empty();
    }));
    CHECK(titles(h.get(), 0) == std::vector<std::string>{"plain"});
}

TEST_CASE("host: private directories", "[host]") {
    const test_scratch_dir scratch;
    const host_paths paths = scratch_paths(scratch.path);
    TestSink sink;
    config cfg;
    cfg.instances = {
        make_instance("temp", "dir", {make_trigger(trigger_match::any, "")}),
        make_instance("kept", "dir", {make_trigger(trigger_match::any, "")}),
    };
    cfg.instances[1].private_dir = private_dir_kind::persistent;

    // a leftover from an earlier run
    const std::string temp_dir = paths_temporary_dir(paths, "temp");
    std::string error;
    REQUIRE(paths_make_dirs(temp_dir, &error));
    test_write_file(paths_join(temp_dir, "stale"), "x");

    {
        const std::lock_guard<std::mutex> lock{private_dirs_mutex};
        private_dirs_seen.clear();
    }
    host_ptr h = start_host(scratch, std::move(cfg), &sink);

    // a query runs after create on each worker, so both creates are done once both sections fill
    host_set_query(h.get(), "q");
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 0).items.empty() && !host_section(h.get(), 1).items.empty();
    }));
    std::vector<private_dir_view> seen;
    {
        const std::lock_guard<std::mutex> lock{private_dirs_mutex};
        seen = private_dirs_seen;
    }
    REQUIRE(seen.size() == 2);

    const std::string kept_dir = paths_persistent_dir(paths, "kept");
    for (const private_dir_view &view : seen) {
        CHECK((view.path == temp_dir || view.path == kept_dir));
        CHECK(view.existed);
        CHECK(view.was_empty);
    }

    h.reset();
    CHECK_FALSE(is_dir(temp_dir));
    CHECK(is_dir(paths.instances_dir));
    CHECK(is_dir(kept_dir));
    CHECK_FALSE(dir_is_empty(kept_dir));
}

TEST_CASE("host: loads a plugin library from plugin_paths", "[host]") {
    const test_scratch_dir scratch;
    TestSink sink;
    config cfg;
    cfg.plugin_paths = {KBD_LAUNCHER_TEST_PLUGIN_DIR};
    cfg.instances = {make_instance("fixture", "fixture-valid", {make_trigger(trigger_match::any, "")})};
    host_ptr h = start_host(scratch, std::move(cfg), &sink);

    // the create outcome is the first wake
    REQUIRE(wake_readable(h.get(), TEST_TIMEOUT_MS));
    host_on_wake(h.get());
    CHECK(host_diagnostics(h.get()).empty());
    CHECK(sink.events.empty());

    host_set_query(h.get(), "q");
    CHECK(host_section(h.get(), 0).generation == 1);
}

namespace {

constexpr std::string_view MIXED_CONFIG = R"(instances:
  - name: "echo"
    plugin: "echo"
    triggers:
      - match: "any"
  - name: "refused"
    plugin: "refuse"
    triggers:
      - match: "any"
  - name: "missing"
    plugin: "nolib"
    triggers:
      - match: "any"
)";

constexpr std::string_view ECHO_CONFIG = R"(instances:
  - name: "echo"
    plugin: "echo"
    triggers:
      - match: "any"
)";

constexpr std::string_view LANG_CONFIG = R"(instances:
  - name: "lang"
    plugin: "lang"
    triggers:
      - match: "any"
)";

constexpr std::string_view QUIT_ECHO_CONFIG = R"(instances:
  - name: "builtin"
    plugin: "builtin"
    triggers:
      - match: "any"
    settings:
      commands:
        - command: "quit"
  - name: "echo"
    plugin: "echo"
    triggers:
      - match: "any"
)";

// an instance "builtin" of the builtin source with settings given as YAML
config_instance make_builtin(std::string_view settings) {
    config_instance instance = make_instance("builtin", "builtin", {make_trigger(trigger_match::any, "")});
    config_diagnostic error;
    kbl_yaml_doc *doc = yaml_doc_parse(settings, &error);
    REQUIRE(doc != nullptr);
    instance.settings_doc = std::shared_ptr<const kbl_yaml_doc>{doc, yaml_doc_free};
    return instance;
}

std::string missing_failure() {
    return fmt::format("instance missing: {} not found in plugin_paths", plugin_file_name("nolib"));
}

} // namespace

TEST_CASE("host: reload over IPC, from a degraded start", "[host]") {
    const test_scratch_dir scratch;
    const host_paths paths = scratch_paths(scratch.path);
    std::string error;
    REQUIRE(paths_make_dirs(paths.runtime_dir, &error));
    REQUIRE(paths_make_dirs(paths.config_dir, &error));

    TestSink sink;
    host_params params;
    params.paths = paths;
    add_test_plugins(&params);
    params.config_errors = {"config.yaml: broken"};
    params.sink = &sink;
    params.serve_ipc = true;
    host_ptr h = host_create(std::move(params), &error);
    REQUIRE(h != nullptr);
    CHECK(host_instance_count(h.get()) == 0);

    std::vector<std::string> reply;
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::reload, &reply) == ipc_client_status::host_error);
    CHECK(reply == std::vector<std::string>{paths.config_file + ": not found"});
    CHECK(diagnostics(h.get()) == reply);

    // the reply waits for the create failure as well
    test_write_file(paths.config_file, MIXED_CONFIG);
    sink.events.clear();
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::reload, &reply) == ipc_client_status::host_error);
    CHECK(reply == std::vector<std::string>{missing_failure(), "instance refused: create failed"});
    CHECK(diagnostics(h.get()) == reply);
    CHECK(host_instance_count(h.get()) == 3);
    CHECK(sink.events == std::vector<std::string>{"instances", "diagnostics", "diagnostics"});

    // a shown query re-runs in the new instances
    host_window_visible(h.get(), true);
    host_set_query(h.get(), "q");
    test_write_file(paths.config_file, ECHO_CONFIG);
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::reload, &reply) == ipc_client_status::ok);
    CHECK(host_instance_count(h.get()) == 1);
    CHECK(host_diagnostics(h.get()).empty());
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 0).items.empty();
    }));
    CHECK(titles(h.get(), 0) == std::vector<std::string>{"q"});

    // an invalid file leaves the running instances alone
    test_write_file(paths.config_file, "instances: 5\n");
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::reload, &reply) == ipc_client_status::host_error);
    CHECK_FALSE(reply.empty());
    CHECK(diagnostics(h.get()) == reply);
    CHECK(host_instance_count(h.get()) == 1);
    CHECK(titles(h.get(), 0) == std::vector<std::string>{"q"});
}

TEST_CASE("host: a reload switches the preferred languages of every instance", "[host]") {
    const test_scratch_dir scratch;
    const host_paths paths = scratch_paths(scratch.path);
    std::string error;
    REQUIRE(paths_make_dirs(paths.runtime_dir, &error));
    REQUIRE(paths_make_dirs(paths.config_dir, &error));

    TestSink sink;
    host_params params;
    params.paths = paths;
    params.cfg.instances = {make_instance("lang", "lang", {make_trigger(trigger_match::any, "")})};
    add_test_plugins(&params);
    params.detected_languages = {"en_US", "C", "de"};
    params.sink = &sink;
    params.serve_ipc = true;
    host_ptr h = host_create(std::move(params), &error);
    REQUIRE(h != nullptr);

    host_window_visible(h.get(), true);
    host_set_query(h.get(), "q");
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 0).items.empty();
    }));
    CHECK(titles(h.get(), 0) == std::vector<std::string>{"en-US", "de"});

    test_write_file(paths.config_file, std::string{"language: \"FR_ca\"\n"} + std::string{LANG_CONFIG});
    std::vector<std::string> reply;
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::reload, &reply) == ipc_client_status::ok);
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 0).items.empty();
    }));
    CHECK(titles(h.get(), 0) == std::vector<std::string>{"fr-CA"});

    // auto goes back to the list detected at startup
    test_write_file(paths.config_file, std::string{"language: auto\n"} + std::string{LANG_CONFIG});
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::reload, &reply) == ipc_client_status::ok);
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 0).items.empty();
    }));
    CHECK(titles(h.get(), 0) == std::vector<std::string>{"en-US", "de"});
}

TEST_CASE("host: a privileged claim wins over a static plugin of the same base name", "[host]") {
    const test_scratch_dir scratch;
    TestSink sink;
    config cfg;
    cfg.instances = {make_instance("t", "test", {make_trigger(trigger_match::any, "")})};
    host_ptr h = start_host(scratch, std::move(cfg), &sink);

    host_set_query(h.get(), "q");
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 0).items.empty();
    }));
    CHECK(titles(h.get(), 0) == std::vector<std::string>{"test q"});
}

TEST_CASE("host: calls from a privileged plugin's own thread follow the generation rules", "[host]") {
    const test_scratch_dir scratch;
    TestSink sink;
    config cfg;
    cfg.instances = {make_instance("t", "test.x", {make_trigger(trigger_match::any, "")})};
    test_privileged_instance.store(nullptr);
    host_ptr h = start_host(scratch, std::move(cfg), &sink);
    const section &results = host_section(h.get(), 0);

    host_set_query(h.get(), "a");
    REQUIRE(pump(h.get(), [&results] {
        return !results.items.empty();
    }));
    kbl_instance *instance = test_privileged_instance.load();
    REQUIRE(instance != nullptr);
    const u64 first = test_privileged_generation.load();

    // a thread of the test stands in for one the plugin runs
    std::thread{[instance, first] {
        std::vector<result_item> late(1);
        late[0].key = "late";
        late[0].title = "late";
        instance_push(instance, first, std::move(late));
        instance_set_image(instance, first, "missing", item_image{image_kind::text, "m"});
        instance_set_image(instance, first, "p", item_image{image_kind::text, "x"});
    }}.join();
    REQUIRE(pump(h.get(), [&results] {
        return results.items[0].image.kind == image_kind::text;
    }));
    // query had returned, which closed pushes
    CHECK(titles(h.get(), 0) == std::vector<std::string>{"test a"});
    CHECK(results.items[0].image.ref == "x");

    host_set_query(h.get(), "b");
    REQUIRE(pump(h.get(), [&results] {
        return !results.items.empty();
    }));
    const u64 second = test_privileged_generation.load();
    std::thread{[instance, first, second] {
        instance_set_image(instance, first, "p", item_image{image_kind::text, "y"});
        instance_diagnostic(instance, second, "marker");
    }}.join();
    REQUIRE(pump(h.get(), [&results] {
        return !results.diagnostics.empty();
    }));
    CHECK(results.diagnostics == std::vector<std::string>{"marker"});
    CHECK(results.items[0].image == item_image{});
}

TEST_CASE("host: a privileged instance has its own private directory", "[host]") {
    const test_scratch_dir scratch;
    const host_paths paths = scratch_paths(scratch.path);
    TestSink sink;
    config cfg;
    cfg.instances = {make_instance("t", "test", {make_trigger(trigger_match::any, "")})};
    test_privileged_instance.store(nullptr);
    host_ptr h = start_host(scratch, std::move(cfg), &sink);

    // the query runs after create
    host_set_query(h.get(), "q");
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 0).items.empty();
    }));
    const kbl_instance *instance = test_privileged_instance.load();
    REQUIRE(instance != nullptr);
    const std::string dir = paths_temporary_dir(paths, "t");
    CHECK(instance_private_dir(instance) == dir);
    CHECK(is_dir(dir));

    h.reset();
    CHECK_FALSE(is_dir(dir));
}

TEST_CASE("host: an invalid privileged setting on reload leaves the instances running", "[host]") {
    const test_scratch_dir scratch;
    const host_paths paths = scratch_paths(scratch.path);
    std::string error;
    REQUIRE(paths_make_dirs(paths.runtime_dir, &error));
    REQUIRE(paths_make_dirs(paths.config_dir, &error));
    test_write_file(paths.config_file, R"(instances:
  - name: "t"
    plugin: "test"
    triggers:
      - match: "any"
    settings:
      bad: 1
)");

    TestSink sink;
    host_params params;
    params.paths = paths;
    params.cfg.instances = {make_instance("t", "test", {make_trigger(trigger_match::any, "")})};
    add_test_plugins(&params);
    params.sink = &sink;
    params.serve_ipc = true;
    host_ptr h = host_create(std::move(params), &error);
    REQUIRE(h != nullptr);

    std::vector<std::string> reply;
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::reload, &reply) == ipc_client_status::host_error);
    CHECK(reply == std::vector<std::string>{paths.config_file + ":7: instances[0].settings: unknown key 'bad'"});

    host_set_query(h.get(), "q");
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 0).items.empty();
    }));
    CHECK(titles(h.get(), 0) == std::vector<std::string>{"test q"});
}

TEST_CASE("builtins: quit and reload", "[host][builtin]") {
    const test_scratch_dir scratch;
    const host_paths paths = scratch_paths(scratch.path);
    std::string error;
    REQUIRE(paths_make_dirs(paths.config_dir, &error));
    test_write_file(paths.config_file, QUIT_ECHO_CONFIG);

    TestSink sink;
    config cfg;
    cfg.instances = {make_builtin(R"(commands:
  - command: "quit"
  - command: "reload"
)")};
    host_ptr h = start_host(scratch, std::move(cfg), &sink);

    SECTION("quit") {
        show_with_item(h.get(), "quit");
        CHECK(titles(h.get(), 0) == std::vector<std::string>{"Quit keyboard-launcher"});
        CHECK(host_activate(h.get(), 0));
        REQUIRE(pump(h.get(), [&sink] {
            return has_event(sink, "quit");
        }));
    }

    SECTION("reload hides the window first") {
        show_with_item(h.get(), "reload");
        CHECK(titles(h.get(), 0) == std::vector<std::string>{"Reload keyboard-launcher"});
        sink.events.clear();

        CHECK(host_activate(h.get(), 0));
        REQUIRE(pump(h.get(), [&sink] {
            return has_event(sink, "instances");
        }));
        CHECK_FALSE(host_shown(h.get()));
        CHECK(sink.events == std::vector<std::string>{"hide", "reset 0", "query ''", "instances", "diagnostics"});
        REQUIRE(host_instance_count(h.get()) == 2);
        CHECK(host_instance_name(h.get(), 1) == "echo");
    }
}

TEST_CASE("builtins: help lists every configured instance", "[host][builtin]") {
    const test_scratch_dir scratch;
    TestSink sink;
    config cfg;
    cfg.instances = {
        make_builtin(R"(commands:
  - command: "help"
    alias: "?"
)"),
        make_instance(
            "echo", "echo", {make_trigger(trigger_match::prefix, "e:"), make_trigger(trigger_match::regex, "x(.*)")}),
        make_instance("refused", "refuse", {make_trigger(trigger_match::any, "")}),
        make_instance("missing", "nolib", {make_trigger(trigger_match::any, "")}),
        make_instance(
            "regexed", "visible",
            {make_trigger(trigger_match::regex, "u\\+(.*)"), make_trigger(trigger_match::prefix, "uni:")}),
    };
    // the prefix comes first on echo, the regex on regexed
    cfg.instances[1].triggers[1].completion = "x";
    cfg.instances[4].triggers[0].completion = "U+";
    host_ptr h = start_host(scratch, std::move(cfg), &sink);
    REQUIRE(pump(h.get(), [&h] {
        return host_diagnostics(h.get()).size() == 2;
    }));
    host_window_visible(h.get(), true);

    host_set_query(h.get(), "?");
    REQUIRE(pump(h.get(), [&h] {
        return host_section(h.get(), 0).items.size() == 5;
    }));
    const std::vector<result_item> &items = host_section(h.get(), 0).items;
    CHECK(
        titles(h.get(), 0) ==
        std::vector<std::string>{"builtin title", "echo title", "refused title", "missing title", "regexed title"});

    // descriptor names fall back to the configured plugin, failures replace descriptions
    CHECK(items[0].subtitle == "Builtin · Builtin host commands · any");
    CHECK(items[1].subtitle == "echo · e:, /x(.*)/");
    CHECK(items[2].subtitle == "refuse · create failed · any");
    CHECK(items[3].subtitle == fmt::format("nolib · {} not found in plugin_paths · any", plugin_file_name("nolib")));

    CHECK(items[1].completion == "e:");
    REQUIRE(items[1].actions.size() == 3);
    CHECK(items[1].actions[0].kind == action_kind::set_query);
    CHECK(items[1].actions[0].args == std::vector<std::string>{"e:"});
    CHECK(items[1].actions[1].kind == action_kind::copy);
    CHECK(items[1].actions[1].args == std::vector<std::string>{"echo"});
    // without a prefix, copying the instance name is the default action
    CHECK(items[2].completion.empty());
    REQUIRE(items[2].actions.size() == 2);
    CHECK(items[2].actions[0].kind == action_kind::copy);
    CHECK(items[2].actions[0].args == std::vector<std::string>{"refused"});
    CHECK(items[2].actions[1].kind == action_kind::copy);
    CHECK(items[2].actions[1].args == std::vector<std::string>{"refuse"});
    // the configured plugin value, not the plugin name the subtitle shows
    REQUIRE(items[0].actions.size() == 2);
    CHECK(items[0].actions[1].args == std::vector<std::string>{"builtin"});
    // a regex trigger's completion serves like a prefix
    CHECK(items[4].completion == "U+");
    REQUIRE(items[4].actions.size() == 3);
    CHECK(items[4].actions[0].kind == action_kind::set_query);
    CHECK(items[4].actions[0].args == std::vector<std::string>{"U+"});

    // terms fold ASCII case and may each match another field
    host_set_query(h.get(), "? title NOLIB");
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 0).items.empty();
    }));
    CHECK(titles(h.get(), 0) == std::vector<std::string>{"missing title"});

    host_set_query(h.get(), "?ECHO");
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 0).items.empty() && host_selection(h.get()).active;
    }));
    CHECK(titles(h.get(), 0) == std::vector<std::string>{"echo title"});
    sink.events.clear();
    CHECK(host_activate(h.get(), 0));
    CHECK(has_event(sink, "query 'e:'"));
}

TEST_CASE("builtins: aliases match in commands order, quit and reload exactly", "[host][builtin]") {
    const test_scratch_dir scratch;
    TestSink sink;
    config cfg;
    cfg.instances = {
        make_builtin(R"(commands:
  - command: "reload"
    alias: "x"
  - command: "help"
    alias: "x"
  - command: "quit"
    alias: "x"
)"),
        make_instance("echo", "echo", {make_trigger(trigger_match::prefix, "e:")}),
    };
    host_ptr h = start_host(scratch, std::move(cfg), &sink);
    host_window_visible(h.get(), true);

    host_set_query(h.get(), "x");
    REQUIRE(pump(h.get(), [&h] {
        return !host_section(h.get(), 0).items.empty();
    }));
    CHECK(
        titles(h.get(), 0) ==
        std::vector<std::string>{"Reload keyboard-launcher", "builtin title", "echo title", "Quit keyboard-launcher"});

    // the space is help's filter, which matches every instance
    host_set_query(h.get(), "x ");
    REQUIRE(pump(h.get(), [&h] {
        return host_section(h.get(), 0).items.size() == 2;
    }));
    CHECK(titles(h.get(), 0) == std::vector<std::string>{"builtin title", "echo title"});
}
