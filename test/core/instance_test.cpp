#include "core/instance.h"
#include "core/paths.h"
#include "core/results.h"
#include "core/str.h"
#include "core/trigger.h"
#include "core/types.h"
#include "plugin_abi.h"
#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr auto TEST_TIMEOUT = std::chrono::seconds{10};

// plugin state shared with the test thread. handlers run on the worker
struct probe final {
    const kbl_host *host = nullptr;
    kbl_instance *instance = nullptr;
    std::function<bool(probe *)> on_create;
    std::function<void(probe *, u64, const kbl_match *)> on_query;
    std::function<u32(probe *, kbl_str, kbl_str)> on_invoke;

    std::mutex mutex;
    std::condition_variable changed;
    std::vector<std::string> calls; // recorded once a call returns
    u32 notifications = 0;
    bool query_entered = false;
    bool released = false;
};

// create has no context argument, instance_start runs one probe at a time
probe *starting_probe = nullptr;

void record(probe *p, std::string call) {
    {
        const std::lock_guard<std::mutex> lock{p->mutex};
        p->calls.push_back(std::move(call));
    }
    p->changed.notify_all();
}

template<typename Pred>
bool wait_until(probe *p, Pred pred) {
    std::unique_lock<std::mutex> lock{p->mutex};
    return p->changed.wait_for(lock, TEST_TIMEOUT, pred);
}

bool wait_calls(probe *p, std::size_t count) {
    return wait_until(p, [p, count] {
        return p->calls.size() >= count;
    });
}

std::vector<std::string> calls(probe *p) {
    const std::lock_guard<std::mutex> lock{p->mutex};
    return p->calls;
}

// the probe records a call before the worker finishes its task: an invoke's result is staged and
// a query's pushes are closed only after the call returns. a visible task queued behind them runs
// once every earlier task is finished, and its recorded call makes count
bool wait_tasks_finished(kbl_instance *instance, probe *p, std::size_t count) {
    instance_visible(instance, 0, {});
    return wait_calls(p, count);
}

std::string joined(const kbl_str *strings, u32 count) {
    std::string out;
    for (u32 i = 0; i < count; ++i) {
        out += ' ';
        out += str_view(strings[i]);
    }
    return out;
}

const kbl_plugin PROBE_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("probe");
    plugin.create = +[](const kbl_host *host, kbl_instance *instance, void **state) -> bool {
        probe *p = starting_probe;
        p->host = host;
        p->instance = instance;
        *state = p;
        const bool ok = p->on_create ? p->on_create(p) : true;
        record(p, "create");
        return ok;
    };
    plugin.destroy = +[](void *state) {
        record(static_cast<probe *>(state), "destroy");
    };
    plugin.query = +[](void *state, u64 generation, const kbl_match *match) {
        probe *p = static_cast<probe *>(state);
        if (p->on_query) {
            p->on_query(p, generation, match);
        }
        record(p, fmt::format("query {}{}", generation, joined(match->captures, match->capture_count)));
    };
    plugin.invoke = +[](void *state, kbl_str action_id, kbl_str item_key) -> u32 {
        probe *p = static_cast<probe *>(state);
        const u32 disposition = p->on_invoke ? p->on_invoke(p, action_id, item_key) : KBL_INVOKE_HIDE;
        record(p, fmt::format("invoke {} {}", str_view(action_id), str_view(item_key)));
        return disposition;
    };
    plugin.visible = +[](void *state, u64 generation, const kbl_str *keys, u32 count) {
        record(static_cast<probe *>(state), fmt::format("visible {}{}", generation, joined(keys, count)));
    };
    return plugin;
}();

instance_params make_params(probe *p) {
    instance_params params;
    params.name = "probe";
    params.plugin = &PROBE_PLUGIN;
    params.item_cap = 100;
    params.notify.context = p;
    params.notify.fn = +[](void *context) {
        probe *target = static_cast<probe *>(context);
        {
            const std::lock_guard<std::mutex> lock{target->mutex};
            ++target->notifications;
        }
        target->changed.notify_all();
    };
    return params;
}

// returns once the outcome of create is staged
instance_ptr start(probe *p, instance_params params) {
    starting_probe = p;
    instance_ptr instance = instance_start(std::move(params));
    REQUIRE(instance != nullptr);
    REQUIRE(wait_until(p, [p] {
        return p->notifications >= 1;
    }));
    return instance;
}

void run_query(kbl_instance *instance, u64 generation, std::vector<std::string> captures) {
    const std::string query = captures.empty() ? "" : captures[0];
    trigger_hit hit;
    hit.captures.assign(captures.begin(), captures.end());
    instance_query(instance, generation, query, hit);
}

instance_updates drain(kbl_instance *instance) {
    instance_updates updates;
    REQUIRE(instance_drain(instance, &updates));
    return updates;
}

kbl_item make_item(std::string_view key) {
    kbl_item item{};
    item.key = str_from(key);
    item.title = str_from(key);
    return item;
}

std::vector<std::string> keys_of(const instance_updates &updates) {
    std::vector<std::string> keys;
    for (const result_item &item : updates.section.items) {
        keys.push_back(item.key);
    }
    return keys;
}

void enter_query(probe *p) {
    {
        const std::lock_guard<std::mutex> lock{p->mutex};
        p->query_entered = true;
    }
    p->changed.notify_all();
}

bool wait_query_entered(probe *p) {
    return wait_until(p, [p] {
        return p->query_entered;
    });
}

// query handlers blocking the worker
void block_until_canceled(probe *p, u64 generation, const kbl_match *) {
    enter_query(p);
    p->host->wait(p->instance, generation, 60000);
}

void block_until_released(probe *p, u64, const kbl_match *) {
    enter_query(p);
    wait_until(p, [p] {
        return p->released;
    });
}

void release(probe *p) {
    {
        const std::lock_guard<std::mutex> lock{p->mutex};
        p->released = true;
    }
    p->changed.notify_all();
}

} // namespace

TEST_CASE("instance: create receives the host services", "[instance]") {
    probe p;
    std::vector<std::string> seen;
    p.on_create = [&seen](probe *self) {
        kbl_str value{};
        const auto get = [self, &value](std::string_view key, u32 index) {
            return self->host->setting(self->instance, str_from(key), index, &value);
        };
        if (get("dir", 0)) {
            seen.push_back(std::string{str_view(value)} + (value.ptr[value.len] == '\0' ? "|nul" : "|none"));
        }
        if (get("roots", 1)) {
            seen.emplace_back(str_view(value));
        }
        seen.push_back(get("roots", 2) ? "past end" : "no roots[2]");
        seen.push_back(get("missing", 0) ? "missing" : "no missing");
        seen.push_back(self->host->setting(self->instance, kbl_str{nullptr, 3}, 0, &value) ? "null" : "no null");
        for (const std::string_view key : {"dir", "roots", "none", "missing"}) {
            u32 count = 0;
            const bool known = self->host->setting_count(self->instance, str_from(key), &count);
            seen.push_back(std::string{key} + (known ? "=" + std::to_string(count) : " unknown"));
        }
        seen.push_back(std::to_string(self->host->item_cap(self->instance)));
        seen.emplace_back(str_view(self->host->private_dir(self->instance)));
        seen.emplace_back(str_view(self->host->config_dir(self->instance)));
        return true;
    };

    instance_params params = make_params(&p);
    params.settings = {{"dir", {"/a"}}, {"roots", {"/x", "/y"}}, {"none", {}}};
    params.item_cap = 7;
    params.private_dir = "/private";
    params.config_dir = "/config";
    instance_ptr instance = start(&p, std::move(params));

    const instance_updates updates = drain(instance.get());
    CHECK(updates.created == true);
    CHECK(
        seen == std::vector<std::string>{"/a|nul", "/y", "no roots[2]", "no missing", "no null", "dir=1", "roots=2",
                    "none=0", "missing unknown", "7", "/private", "/config"});

    instance.reset();
    CHECK(calls(&p) == std::vector<std::string>{"create", "destroy"});
}

TEST_CASE("instance: a failed create disables the instance", "[instance]") {
    probe p;
    p.on_create = [](probe *) {
        return false;
    };
    instance_ptr instance = start(&p, make_params(&p));

    CHECK(drain(instance.get()).created == false);
    run_query(instance.get(), 1, {"q"});
    instance_invoke(instance.get(), "a", "k");
    instance.reset();
    CHECK(calls(&p) == std::vector<std::string>{"create"});
}

TEST_CASE("instance: a query stages layout, items, images and diagnostics", "[instance]") {
    probe p;
    std::string match_text;
    p.on_query = [&match_text](probe *self, u64 generation, const kbl_match *match) {
        match_text = fmt::format(
            "{} {} {} {} {} {} {} {}", str_view(match->query), match->trigger_index, match->capture_count,
            match->captures[1].ptr[match->captures[1].len] == '\0', match->capture_set[0], match->capture_set[1],
            match->capture_set[2], match->captures[2].ptr != nullptr && match->captures[2].len == 0);
        const kbl_host *host = self->host;
        host->set_layout(self->instance, generation, KBL_LAYOUT_GRID);
        host->set_layout(self->instance, generation, 7);
        const kbl_item first[] = {make_item("a"), make_item("b")};
        host->push_items(self->instance, generation, first, 2);
        const kbl_item second[] = {make_item("c")};
        host->push_items(self->instance, generation, second, 1);
        host->set_image(self->instance, generation, str_from("b"), KBL_IMAGE_FILE, str_from("/b.png"));
        host->set_image(self->instance, generation, str_from("unknown"), KBL_IMAGE_FILE, str_from("/u.png"));
        host->set_image(self->instance, generation, str_from("a"), KBL_IMAGE_FILE, str_from("a.png"));
        host->diagnostic(self->instance, generation, str_from("slow disk"));
    };
    instance_ptr instance = start(&p, make_params(&p));
    REQUIRE(drain(instance.get()).created == true);

    trigger_hit hit;
    hit.trigger_index = 2;
    hit.captures = {"vid foo", "foo", std::nullopt};
    instance_query(instance.get(), 5, "vid foo", hit);
    REQUIRE(wait_calls(&p, 2));
    CHECK(calls(&p)[1] == "query 5 vid foo foo ");
    CHECK(match_text == "vid foo 2 3 true true true false true");
    CHECK(instance_generation(instance.get()) == 5);

    instance_updates updates = drain(instance.get());
    CHECK_FALSE(updates.created.has_value());
    CHECK(updates.section.generation == 5);
    CHECK(updates.section.layout == section_layout::grid);
    CHECK(keys_of(updates) == std::vector<std::string>{"a", "b", "c"});
    REQUIRE(updates.section.images.size() == 1);
    CHECK(updates.section.images[0].key == "b");
    CHECK(updates.section.images[0].image == item_image{image_kind::file, "/b.png"});
    CHECK(updates.section.diagnostics == std::vector<std::string>{"slow disk"});

    // one notification for create, one for everything the query staged before the drain
    CHECK(wait_until(&p, [&p] {
        return p.notifications == 2;
    }));
    CHECK_FALSE(instance_drain(instance.get(), &updates));
}

TEST_CASE("instance: the item cap bounds how much of a batch is read", "[instance]") {
    probe p;
    p.on_query = [](probe *self, u64 generation, const kbl_match *) {
        // the count lies about the array. ASan flags any read past the cap
        kbl_item batch[] = {make_item("x"), make_item("a"), make_item("b")};
        batch[0].title = kbl_str{nullptr, 0};
        self->host->push_items(self->instance, generation, batch, 1000);
        self->host->push_items(self->instance, generation, batch + 1, 1);
    };
    instance_params params = make_params(&p);
    params.item_cap = 2;
    instance_ptr instance = start(&p, std::move(params));

    run_query(instance.get(), 1, {"q"});
    REQUIRE(wait_calls(&p, 2));
    CHECK(keys_of(drain(instance.get())) == std::vector<std::string>{"a", "b"});
}

TEST_CASE("instance: duplicate and invalid items are dropped, the rest of the batch kept", "[instance]") {
    probe p;
    p.on_query = [](probe *self, u64 generation, const kbl_match *) {
        kbl_item batch[] = {make_item("a"), make_item("a"), make_item("bad"), make_item("b")};
        batch[2].key = kbl_str{nullptr, 0};
        self->host->push_items(self->instance, generation, batch, 4);
        self->host->push_items(self->instance, generation, batch + 3, 1);
    };
    instance_ptr instance = start(&p, make_params(&p));

    run_query(instance.get(), 1, {"q"});
    REQUIRE(wait_calls(&p, 2));
    CHECK(keys_of(drain(instance.get())) == std::vector<std::string>{"a", "b"});
}

TEST_CASE("instance: item highlights show only with show_highlights, unknown flag bits ignored", "[instance]") {
    probe p;
    p.on_query = [](probe *self, u64 generation, const kbl_match *) {
        kbl_item batch[] = {make_item("plain"), make_item("lit"), make_item("unknown"), make_item("mixed")};
        batch[1].flags = KBL_ITEM_HIGHLIGHT;
        batch[2].flags = 0x80000000u;
        batch[3].flags = KBL_ITEM_HIGHLIGHT | 0x80000000u;
        self->host->push_items(self->instance, generation, batch, 4);
    };
    instance_params params = make_params(&p);
    std::vector<bool> expected;
    SECTION("shown") {
        params.show_highlights = true;
        expected = {false, true, false, true};
    }
    SECTION("not shown") {
        expected = {false, false, false, false};
    }
    instance_ptr instance = start(&p, std::move(params));

    run_query(instance.get(), 1, {"q"});
    REQUIRE(wait_calls(&p, 2));
    const instance_updates updates = drain(instance.get());
    CHECK(keys_of(updates) == std::vector<std::string>{"plain", "lit", "unknown", "mixed"});
    std::vector<bool> highlights;
    for (const result_item &item : updates.section.items) {
        highlights.push_back(item.highlight);
    }
    CHECK(highlights == expected);
}

TEST_CASE("instance: after query returns only pushes are discarded", "[instance]") {
    probe p;
    p.on_query = [](probe *self, u64 generation, const kbl_match *) {
        const kbl_item item = make_item("a");
        self->host->push_items(self->instance, generation, &item, 1);
    };
    instance_ptr instance = start(&p, make_params(&p));

    run_query(instance.get(), 1, {"q"});
    REQUIRE(wait_tasks_finished(instance.get(), &p, 3));
    drain(instance.get());

    // a plugin-owned thread delivering late
    const kbl_item late = make_item("late");
    p.host->push_items(p.instance, 1, &late, 1);
    p.host->set_image(p.instance, 1, str_from("a"), KBL_IMAGE_FILE, str_from("/a.png"));
    p.host->set_layout(p.instance, 1, KBL_LAYOUT_GRID);
    p.host->diagnostic(p.instance, 1, str_from("late"));

    const instance_updates updates = drain(instance.get());
    CHECK(updates.section.items.empty());
    CHECK(updates.section.images.size() == 1);
    CHECK(updates.section.layout == section_layout::grid);
    CHECK(updates.section.diagnostics == std::vector<std::string>{"late"});
}

TEST_CASE("instance: a superseded generation is canceled and its updates discarded", "[instance]") {
    probe p;
    p.on_query = [](probe *self, u64 generation, const kbl_match *) {
        const kbl_item item = make_item("a");
        self->host->push_items(self->instance, generation, &item, 1);
    };
    instance_ptr instance = start(&p, make_params(&p));

    run_query(instance.get(), 1, {"q"});
    REQUIRE(wait_calls(&p, 2));
    CHECK_FALSE(p.host->is_canceled(p.instance, 1));
    CHECK(p.host->wait(p.instance, 1, 1));

    run_query(instance.get(), 2, {"qq"});
    REQUIRE(wait_calls(&p, 3));
    CHECK(p.host->is_canceled(p.instance, 1));
    CHECK_FALSE(p.host->is_canceled(p.instance, 2));
    CHECK(p.host->is_canceled(p.instance, 0));
    CHECK_FALSE(p.host->wait(p.instance, 1, 60000));

    p.host->set_image(p.instance, 1, str_from("a"), KBL_IMAGE_FILE, str_from("/a.png"));
    p.host->diagnostic(p.instance, 1, str_from("stale"));
    const instance_updates updates = drain(instance.get());
    CHECK(updates.section.generation == 2);
    CHECK(keys_of(updates) == std::vector<std::string>{"a"});
    CHECK(updates.section.images.empty());
    CHECK(updates.section.diagnostics.empty());

    instance_cancel(instance.get());
    CHECK(instance_generation(instance.get()) == 0);
    CHECK(p.host->is_canceled(p.instance, 2));
}

TEST_CASE("instance: wait returns false once the generation is canceled", "[instance]") {
    probe p;
    p.on_query = block_until_canceled;
    instance_ptr instance = start(&p, make_params(&p));

    run_query(instance.get(), 1, {"q"});
    REQUIRE(wait_query_entered(&p));
    instance_cancel(instance.get());
    REQUIRE(wait_calls(&p, 2));
    CHECK(calls(&p)[1] == "query 1 q");
}

TEST_CASE("instance: plugin diagnostics are limited per generation", "[instance]") {
    probe p;
    p.on_query = [](probe *self, u64 generation, const kbl_match *) {
        self->host->diagnostic(self->instance, generation, kbl_str{"", 0});
        self->host->diagnostic(self->instance, generation, str_from("\xFF"));
        for (u32 i = 0; i < KBL_MAX_DIAGNOSTICS + 2; ++i) {
            const std::string text = fmt::format("d{}", i);
            self->host->diagnostic(self->instance, generation, str_from(text));
        }
    };
    instance_ptr instance = start(&p, make_params(&p));

    run_query(instance.get(), 1, {"q"});
    REQUIRE(wait_calls(&p, 2));
    CHECK(drain(instance.get()).section.diagnostics == std::vector<std::string>{"d0", "d1", "d2", "d3"});

    run_query(instance.get(), 2, {"q"});
    REQUIRE(wait_calls(&p, 3));
    CHECK(drain(instance.get()).section.diagnostics.size() == KBL_MAX_DIAGNOSTICS);
}

TEST_CASE("instance: diagnostics from invoke travel with its result within the limit", "[instance]") {
    probe p;
    p.on_query = [](probe *self, u64 generation, const kbl_match *) {
        for (u32 i = 0; i + 1 < KBL_MAX_DIAGNOSTICS; ++i) {
            const std::string text = fmt::format("d{}", i);
            self->host->diagnostic(self->instance, generation, str_from(text));
        }
    };
    p.on_invoke = [](probe *self, kbl_str, kbl_str) -> u32 {
        self->host->diagnostic(self->instance, 2, str_from("other generation"));
        self->host->diagnostic(self->instance, 1, str_from("i0"));
        self->host->diagnostic(self->instance, 1, str_from("i1"));
        return KBL_INVOKE_KEEP_RESULTS;
    };
    instance_ptr instance = start(&p, make_params(&p));
    drain(instance.get());

    run_query(instance.get(), 1, {"q"});
    REQUIRE(wait_calls(&p, 2));
    drain(instance.get());
    instance_invoke(instance.get(), "x", "k");
    REQUIRE(wait_tasks_finished(instance.get(), &p, 4));

    const instance_updates updates = drain(instance.get());
    CHECK(updates.section.diagnostics.empty());
    REQUIRE(updates.invokes.size() == 1);
    CHECK(updates.invokes[0].diagnostics == std::vector<std::string>{"i0"});
}

TEST_CASE("instance: task deque replacement rules", "[instance]") {
    probe p;
    p.on_query = [](probe *self, u64 generation, const kbl_match *match) {
        if (generation == 1) {
            block_until_released(self, generation, match);
        }
    };
    instance_ptr instance = start(&p, make_params(&p));

    run_query(instance.get(), 1, {"q"});
    REQUIRE(wait_query_entered(&p));

    SECTION("a query replaces a queued query and drops older visible tasks") {
        instance_visible(instance.get(), 1, {"a"});
        run_query(instance.get(), 2, {"q2"});
        instance_visible(instance.get(), 2, {"b"});
        run_query(instance.get(), 3, {"q3"});
        instance_visible(instance.get(), 3, {"c", "d"});
        release(&p);
        REQUIRE(wait_calls(&p, 4));
        CHECK(calls(&p) == std::vector<std::string>{"create", "query 1 q", "query 3 q3", "visible 3 c d"});
    }
    SECTION("a visible replaces a queued visible in place") {
        run_query(instance.get(), 2, {"q2"});
        instance_visible(instance.get(), 2, {"a"});
        instance_invoke(instance.get(), "act", "key");
        instance_visible(instance.get(), 2, {"b"});
        release(&p);
        REQUIRE(wait_calls(&p, 5));
        CHECK(
            calls(&p) ==
            std::vector<std::string>{"create", "query 1 q", "query 2 q2", "visible 2 b", "invoke act key"});
    }
}

TEST_CASE("instance: invoke cancels the generation and hands over a follow-up", "[instance]") {
    probe p;
    const kbl_str text[] = {str_from("secret")};
    const kbl_str id[] = {str_from("again")};
    p.on_invoke = [&text, &id](probe *self, kbl_str action_id, kbl_str) -> u32 {
        kbl_action action{};
        action.label = str_from("Copy");
        action.kind = KBL_ACTION_COPY;
        action.flags = KBL_ACTION_SENSITIVE;
        action.args = text;
        action.arg_count = 1;

        if (str_view(action_id) == "copy") {
            kbl_action first = action;
            first.label = str_from("First");
            self->host->follow_up(self->instance, &first);
            self->host->follow_up(self->instance, &action);

            kbl_action invoke = action;
            invoke.kind = KBL_ACTION_INVOKE;
            invoke.args = id;
            self->host->follow_up(self->instance, &invoke);
            const kbl_str prompt_args[] = {str_from("again"), str_from("Passphrase")};
            kbl_action prompt = action;
            prompt.kind = KBL_ACTION_PROMPT;
            prompt.args = prompt_args;
            prompt.arg_count = 2;
            self->host->follow_up(self->instance, &prompt);
            self->host->follow_up(self->instance, nullptr);
            return KBL_INVOKE_KEEP_SHOWN;
        }
        if (str_view(action_id) == "keep") {
            return KBL_INVOKE_KEEP_SHOWN;
        }
        return str_view(action_id) == "keep results" ? KBL_INVOKE_KEEP_RESULTS : 7;
    };
    instance_ptr instance = start(&p, make_params(&p));
    drain(instance.get());

    run_query(instance.get(), 1, {"q"});
    REQUIRE(wait_calls(&p, 2));
    instance_invoke(instance.get(), "copy", "k");
    CHECK(instance_generation(instance.get()) == 0);
    CHECK(p.host->is_canceled(p.instance, 1));
    instance_invoke(instance.get(), "keep", "k");
    instance_invoke(instance.get(), "keep results", "k");
    instance_invoke(instance.get(), "unknown", "k");
    REQUIRE(wait_tasks_finished(instance.get(), &p, 7));

    // outside invoke, from the test thread
    const kbl_action stray = [&text] {
        kbl_action action{};
        action.label = str_from("Stray");
        action.kind = KBL_ACTION_OPEN;
        action.args = text;
        action.arg_count = 1;
        return action;
    }();
    p.host->follow_up(p.instance, &stray);

    const instance_updates updates = drain(instance.get());
    REQUIRE(updates.invokes.size() == 4);
    CHECK(updates.invokes[0].disposition == invoke_disposition::keep_shown);
    REQUIRE(updates.invokes[0].follow_up.has_value());
    CHECK(updates.invokes[0].follow_up->label == "Copy");
    CHECK(updates.invokes[0].follow_up->kind == action_kind::copy);
    CHECK(updates.invokes[0].follow_up->sensitive);
    CHECK(updates.invokes[0].follow_up->args == std::vector<std::string>{"secret"});
    CHECK(updates.invokes[1].disposition == invoke_disposition::keep_shown);
    CHECK_FALSE(updates.invokes[1].follow_up.has_value());
    CHECK(updates.invokes[2].disposition == invoke_disposition::keep_results);
    CHECK_FALSE(updates.invokes[2].follow_up.has_value());
    CHECK(updates.invokes[3].disposition == invoke_disposition::hide);
    CHECK_FALSE(updates.invokes[3].follow_up.has_value());
}

TEST_CASE("instance: resume reopens the generation an invoke canceled", "[instance]") {
    probe p;
    p.on_query = [](probe *self, u64 generation, const kbl_match *) {
        const kbl_item item = make_item("a");
        self->host->push_items(self->instance, generation, &item, 1);
    };
    instance_ptr instance = start(&p, make_params(&p));
    drain(instance.get());

    run_query(instance.get(), 1, {"q"});
    REQUIRE(wait_calls(&p, 2));
    drain(instance.get());
    instance_invoke(instance.get(), "x", "a");
    REQUIRE(wait_tasks_finished(instance.get(), &p, 4));
    drain(instance.get());

    CHECK_FALSE(instance_resume(instance.get(), 2));
    CHECK(instance_resume(instance.get(), 1));
    CHECK_FALSE(instance_resume(instance.get(), 1));
    CHECK(instance_generation(instance.get()) == 1);
    CHECK_FALSE(p.host->is_canceled(p.instance, 1));

    // keys pushed before the invoke still take images, pushes stay closed
    const kbl_item late = make_item("b");
    p.host->push_items(p.instance, 1, &late, 1);
    p.host->set_image(p.instance, 1, str_from("a"), KBL_IMAGE_ICON, str_from("icon"));
    const instance_updates updates = drain(instance.get());
    CHECK(updates.section.generation == 1);
    CHECK(updates.section.items.empty());
    REQUIRE(updates.section.images.size() == 1);
    CHECK(updates.section.images[0].key == "a");

    SECTION("not after a newer generation started") {
        instance_invoke(instance.get(), "x", "a");
        run_query(instance.get(), 2, {"r"});
        CHECK_FALSE(instance_resume(instance.get(), 1));
        CHECK(instance_generation(instance.get()) == 2);
    }
}

TEST_CASE("instance: destroy drops queued query and visible tasks and runs last", "[instance]") {
    probe p;
    p.on_query = block_until_released;
    instance_ptr instance = start(&p, make_params(&p));

    run_query(instance.get(), 1, {"q"});
    REQUIRE(wait_query_entered(&p));
    instance_invoke(instance.get(), "act", "key");
    run_query(instance.get(), 2, {"q2"});
    instance_visible(instance.get(), 2, {"a"});

    // destroy cancels generation 2 only after pruning the queue, which wait observes
    std::thread destroyer{[&instance] {
        instance.reset();
    }};
    CHECK_FALSE(p.host->wait(p.instance, 2, 10000));
    release(&p);
    destroyer.join();
    CHECK(calls(&p) == std::vector<std::string>{"create", "query 1 q", "invoke act key", "destroy"});
}

TEST_CASE("instance: YAML files resolve against the config directory", "[instance]") {
    const test_scratch_dir scratch;
    test_write_file(paths_join(scratch.path, "doc.yaml"), "a: b\n");

    probe p;
    std::string seen;
    p.on_create = [&seen](probe *self) {
        const kbl_host *host = self->host;
        kbl_yaml_error error{};
        const kbl_yaml_doc *missing = host->yaml_load(self->instance, str_from("missing.yaml"), &error);
        seen = fmt::format("{} {} {}", missing == nullptr, error.line, error.message);

        kbl_yaml_doc *doc = host->yaml_load(self->instance, str_from("doc.yaml"), &error);
        kbl_yaml_node entry{};
        if (doc != nullptr && host->yaml_node(doc, 1, &entry)) {
            seen += fmt::format(" {}={}", str_view(entry.key), str_view(entry.scalar));
        }
        // left for the host to free after destroy
        return true;
    };
    instance_params params = make_params(&p);
    params.config_dir = scratch.path;
    instance_ptr instance = start(&p, std::move(params));
    instance.reset();
    CHECK(seen == "true 0 not found a=b");
}

TEST_CASE("instance: translate writes only a result that fits with its NUL", "[instance]") {
    probe p;
    instance_ptr instance = start(&p, make_params(&p));
    const kbl_arg args[] = {{str_from("name"), str_from("clip")}};
    kbl_message message{};
    message.singular = str_from("Play {name}");
    message.args = args;
    message.arg_count = 1;

    char buffer[16];
    std::memset(buffer, 'x', sizeof(buffer));
    CHECK(p.host->translate(p.instance, &message, buffer, 9) == 9);
    CHECK(buffer[0] == 'x');
    CHECK(p.host->translate(p.instance, &message, nullptr, 0) == 9);
    CHECK(p.host->translate(p.instance, &message, buffer, 10) == 9);
    CHECK(std::string_view{buffer} == "Play clip");

    // refused messages leave a lone NUL where there is room
    const kbl_arg bad[] = {{str_from("name"), str_from("\xff")}};
    message.args = bad;
    CHECK(p.host->translate(p.instance, &message, buffer, sizeof(buffer)) == 0);
    CHECK(buffer[0] == '\0');
}

TEST_CASE("instance: expand path resolves a leading ~ into the plugin buffer", "[instance]") {
    probe p;
    instance_params params = make_params(&p);
    params.home = "/home/u";
    instance_ptr instance = start(&p, std::move(params));
    const auto expand = [&p](kbl_str path) {
        char buffer[64];
        std::memset(buffer, 'x', sizeof(buffer));
        const std::size_t len = p.host->expand_path(p.instance, path, buffer, sizeof(buffer));
        return fmt::format("{} {}", len, buffer[0] == 'x' ? "<untouched>" : std::string_view{buffer});
    };

    CHECK(expand(str_from("~")) == "7 /home/u");
    CHECK(expand(str_from("~/Videos")) == "14 /home/u/Videos");
    CHECK(expand(str_from("~other/x")) == "8 ~other/x");
    CHECK(expand(str_from("rel/~")) == "5 rel/~");
    CHECK(expand(str_from("\xff")) == "0 ");
    CHECK(expand(kbl_str{nullptr, 2}) == "0 ");

    // the home directory can push a path within the limit beyond it
    const std::string longest = "~/" + std::string(KBL_MAX_STR_LEN - 2, 'a');
    CHECK(p.host->expand_path(p.instance, str_from(longest), nullptr, 0) == 0);

    char small[14];
    std::memset(small, 'x', sizeof(small));
    CHECK(p.host->expand_path(p.instance, str_from("~/Videos"), small, sizeof(small)) == 14);
    CHECK(small[0] == 'x');
}

TEST_CASE("instance: language returns the preferred languages in order", "[instance]") {
    probe p;
    instance_params params = make_params(&p);
    params.languages = {"de-AT", "en"};
    instance_ptr instance = start(&p, std::move(params));

    std::vector<std::string> seen;
    kbl_str tag{};
    for (u32 i = 0; i < 8 && p.host->language(p.instance, i, &tag); ++i) {
        seen.push_back(std::string{str_view(tag)} + (tag.ptr[tag.len] == '\0' ? "|nul" : "|none"));
    }
    CHECK(seen == std::vector<std::string>{"de-AT|nul", "en|nul"});
    CHECK_FALSE(p.host->language(p.instance, UINT32_MAX, &tag));
}

TEST_CASE("instance: destroy cancels a running query", "[instance]") {
    probe p;
    p.on_query = block_until_canceled;
    instance_ptr instance = start(&p, make_params(&p));

    run_query(instance.get(), 1, {"q"});
    REQUIRE(wait_query_entered(&p));
    instance.reset();
    CHECK(calls(&p) == std::vector<std::string>{"create", "query 1 q", "destroy"});
}
