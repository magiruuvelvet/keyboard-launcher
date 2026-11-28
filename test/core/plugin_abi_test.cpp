#include "core/plugin_abi.h"
#include "core/str.h"
#include "core/types.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

KBD_LAUNCHER_C_ABI const kbl_plugin *test_c_plugin_entry(void);

namespace {

struct recorded_action final {
    std::string label;
    u32 kind = 0;
    u32 flags = 0;
    std::vector<std::string> args;
    std::string cwd;
};

struct recorded_item final {
    std::string key, title, subtitle, image, completion;
    std::vector<recorded_action> actions;
};

struct recorder final {
    kbl_instance *instance = nullptr;
    u64 generation = 0;
    u32 layout = 0;
    std::vector<recorded_item> items;
    std::vector<std::string> diagnostics;
    recorded_action follow_up;
};

recorder rec;

recorded_action record_action(const kbl_action &action) {
    recorded_action out;
    out.label = str_view(action.label);
    out.kind = action.kind;
    out.flags = action.flags;
    for (u32 i = 0; i < action.arg_count; ++i) {
        out.args.emplace_back(str_view(action.args[i]));
    }
    out.cwd = str_view(action.cwd);
    return out;
}

// only the services the C plugin calls; the others stay null
kbl_host make_host() {
    kbl_host host{};
    host.set_layout = +[](kbl_instance *instance, u64 generation, u32 layout) {
        rec.instance = instance;
        rec.generation = generation;
        rec.layout = layout;
    };
    host.push_items = +[](kbl_instance *instance, u64 generation, const kbl_item *items, u32 count) {
        rec.instance = instance;
        rec.generation = generation;
        for (u32 i = 0; i < count; ++i) {
            const kbl_item &item = items[i];
            recorded_item out;
            out.key = str_view(item.key);
            out.title = str_view(item.title);
            out.subtitle = str_view(item.subtitle);
            out.image = str_view(item.image);
            out.completion = str_view(item.completion);
            for (u32 a = 0; a < item.action_count; ++a) {
                out.actions.push_back(record_action(item.actions[a]));
            }
            rec.items.push_back(out);
        }
    };
    host.diagnostic = +[](kbl_instance *instance, u64 generation, kbl_str message) {
        rec.instance = instance;
        rec.generation = generation;
        rec.diagnostics.emplace_back(str_view(message));
    };
    host.follow_up = +[](kbl_instance *instance, const kbl_action *action) {
        rec.instance = instance;
        rec.follow_up = record_action(*action);
    };
    return host;
}

} // namespace

TEST_CASE("plugin abi: C plugin descriptor", "[plugin_abi]") {
    const kbl_plugin *plugin = test_c_plugin_entry();
    REQUIRE(plugin != nullptr);
    CHECK(plugin->abi_version == KBL_ABI_VERSION);
    CHECK(str_view(plugin->id) == "c-plugin");
    CHECK(str_view(plugin->name) == "C plugin");
    CHECK(str_view(plugin->description) == "Written in C");
    CHECK(plugin->create != nullptr);
    CHECK(plugin->destroy != nullptr);
    CHECK(plugin->query != nullptr);
    CHECK(plugin->invoke != nullptr);
    CHECK(plugin->visible == nullptr);
}

TEST_CASE("plugin abi: calls cross between C and C++", "[plugin_abi]") {
    rec = recorder{};
    const kbl_plugin *plugin = test_c_plugin_entry();
    const kbl_host host = make_host();

    // the token is opaque to the plugin and only compared here, never dereferenced
    int token_target = 0;
    kbl_instance *instance = reinterpret_cast<kbl_instance *>(&token_target);

    void *state = nullptr;
    REQUIRE(plugin->create(&host, instance, &state));
    REQUIRE(state != nullptr);

    const kbl_str captures[2] = {str_from("v clip.mkv"), str_from("clip.mkv")};
    const kbl_match match{str_from("v clip.mkv"), 3, captures, 2};
    plugin->query(state, 42, &match);

    CHECK(rec.instance == instance);
    CHECK(rec.generation == 42);
    CHECK(rec.layout == KBL_LAYOUT_GRID);
    REQUIRE(rec.items.size() == 1);
    const recorded_item &item = rec.items[0];
    CHECK(item.key == "key");
    CHECK(item.title == "title");
    CHECK(item.subtitle == "subtitle");
    CHECK(item.image == "video");
    CHECK(item.completion == "completion");
    REQUIRE(item.actions.size() == 1);
    CHECK(item.actions[0].label == "Play");
    CHECK(item.actions[0].kind == KBL_ACTION_SPAWN);
    CHECK(item.actions[0].flags == 0);
    CHECK(item.actions[0].args == std::vector<std::string>{"mpv", "clip.mkv"});
    CHECK(item.actions[0].cwd == "/tmp");
    CHECK(rec.diagnostics == std::vector<std::string>{"backend down"});

    CHECK(plugin->invoke(state, str_from("secret"), str_from("item")) == KBL_INVOKE_KEEP_SHOWN);
    CHECK(rec.follow_up.label == "item");
    CHECK(rec.follow_up.kind == KBL_ACTION_COPY);
    CHECK(rec.follow_up.flags == KBL_ACTION_SENSITIVE);
    CHECK(rec.follow_up.args == std::vector<std::string>{"secret"});
    CHECK(rec.follow_up.cwd.empty());

    plugin->destroy(state);
}
