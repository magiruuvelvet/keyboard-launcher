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

#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <dirent.h>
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

    void quit_requested() override {
        this->events.push_back("quit");
    }
};

struct echo_state final {
    const kbl_host *host;
    kbl_instance *instance;
};

bool echo_create(const kbl_host *host, kbl_instance *instance, void **state) {
    *state = new (std::nothrow) echo_state{host, instance};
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
    DIR *dir = ::opendir(path.c_str());
    if (dir == nullptr) {
        return false;
    }
    bool empty = true;
    while (const dirent *entry = ::readdir(dir)) {
        const std::string_view name = entry->d_name;
        if (name != "." && name != "..") {
            empty = false;
        }
    }
    ::closedir(dir);
    return empty;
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

const std::vector<host_builtin> BUILTINS = {
    {"echo", &ECHO_PLUGIN},
    {"refuse", &REFUSE_PLUGIN},
    {"dir", &DIR_PLUGIN},
};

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
    return make_instance(std::move(name), "builtin.echo", {make_trigger(trigger_match::any, "")});
}

host_ptr start_host(const test_scratch_dir &scratch, config cfg, TestSink *sink) {
    host_params params;
    params.paths = scratch_paths(scratch.path);
    params.cfg = std::move(cfg);
    params.builtins = BUILTINS;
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
        make_instance("refused", "builtin.refuse", {make_trigger(trigger_match::any, "")}),
        echo_any("echo"),
    };
    host_ptr h = start_host(scratch, std::move(cfg), &sink);

    CHECK(host_instance_count(h.get()) == 4);
    CHECK(
        diagnostics(h.get()) == std::vector<std::string>{
                                    "instance missing: " + plugin_file_name("nolib") + " not found in plugin_paths",
                                    "instance unknown: unknown builtin 'nope'",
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
        make_instance("a", "builtin.echo", {make_trigger(trigger_match::prefix, "a ")}),
        make_instance(
            "b", "builtin.echo",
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

TEST_CASE("host: selection follows generations and navigation", "[host]") {
    const test_scratch_dir scratch;
    TestSink sink;
    config cfg;
    cfg.instances = {
        make_instance("a", "builtin.echo", {make_trigger(trigger_match::prefix, "a ")}),
        make_instance("b", "builtin.echo", {make_trigger(trigger_match::prefix, "b ")}),
        echo_any("rest"),
    };
    host_ptr h = start_host(scratch, std::move(cfg), &sink);
    CHECK_FALSE(host_selection(h.get()).active);

    host_set_query(h.get(), "a x");
    REQUIRE(pump(h.get(), [&h] {
        return host_section(h.get(), 0).items.size() == 2 && host_section(h.get(), 2).items.size() == 1;
    }));
    const selection &selected = host_selection(h.get());
    CHECK(selected.mode == selection_mode::automatic);
    CHECK(selected.active);
    CHECK(selected.instance == 0);
    CHECK(selected.item == 0);
    // the sections may arrive in either order, each moving the automatic selection
    REQUIRE(sink.selection_changes >= 1);
    sink.selection_changes = 0;

    CHECK(host_navigate(h.get(), selection_move::down, 1));
    CHECK(host_navigate(h.get(), selection_move::down, 1));
    CHECK(selected.mode == selection_mode::tracking);
    CHECK(selected.instance == 2);
    CHECK(selected.key == "c0");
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
    CHECK(selected.mode == selection_mode::automatic);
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
    CHECK(send_command(h.get(), paths.socket_file, ipc_command::reload, &diagnostics) == ipc_client_status::host_error);
    CHECK(diagnostics == std::vector<std::string>{"reload is not implemented"});

    CHECK(send_command(h.get(), paths.socket_file, ipc_command::quit, &diagnostics) == ipc_client_status::ok);
    CHECK(sink.events == std::vector<std::string>{"quit"});

    h.reset();
    CHECK(::access(paths.socket_file.c_str(), F_OK) != 0);
}

TEST_CASE("host: private directories", "[host]") {
    const test_scratch_dir scratch;
    const host_paths paths = scratch_paths(scratch.path);
    TestSink sink;
    config cfg;
    cfg.instances = {
        make_instance("temp", "builtin.dir", {make_trigger(trigger_match::any, "")}),
        make_instance("kept", "builtin.dir", {make_trigger(trigger_match::any, "")}),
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
