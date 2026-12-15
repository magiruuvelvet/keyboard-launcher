#include "core/plugin_abi.h"
#include "core/results.h"
#include "core/str.h"
#include "core/types.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>
#include <vector>

namespace {

kbl_action make_action(u32 kind, const kbl_str *args, u32 arg_count) {
    kbl_action action{};
    action.label = str_from("Run");
    action.kind = kind;
    action.args = args;
    action.arg_count = arg_count;
    return action;
}

kbl_item make_item(const kbl_action *actions, u32 action_count) {
    kbl_item item{};
    item.key = str_from("k");
    item.title = str_from("Title");
    item.actions = actions;
    item.action_count = action_count;
    return item;
}

std::string action_rejection(const kbl_action &action) {
    result_action out;
    std::string error;
    CHECK_FALSE(results_copy_action(action, &out, &error));
    return error;
}

std::string item_rejection(const kbl_item &item) {
    result_item out;
    std::string error;
    CHECK_FALSE(results_copy_item(item, &out, &error));
    return error;
}

} // namespace

TEST_CASE("results: an item is copied with its actions", "[results]") {
    const kbl_str argv[] = {str_from("mpv"), str_from(""), str_from("/v/a.mkv")};
    const kbl_str text[] = {str_from("secret")};
    kbl_action actions[] = {make_action(KBL_ACTION_SPAWN, argv, 3), make_action(KBL_ACTION_COPY, text, 1)};
    actions[0].cwd = str_from("/v");
    actions[0].flags = KBL_ACTION_SENSITIVE;
    actions[1].flags = KBL_ACTION_SENSITIVE | 0x80;
    actions[1].cwd = str_from("/ignored");

    kbl_item item = make_item(actions, 2);
    item.subtitle = str_from("Sub");
    item.image = str_from("video-x-generic");
    item.image_kind = KBL_IMAGE_ICON;
    item.completion = str_from("a.mkv");

    result_item out;
    std::string error;
    REQUIRE(results_copy_item(item, &out, &error));
    CHECK(out.key == "k");
    CHECK(out.title == "Title");
    CHECK(out.subtitle == "Sub");
    CHECK(out.image == item_image{image_kind::icon, "video-x-generic"});
    CHECK(out.completion == "a.mkv");
    REQUIRE(out.actions.size() == 2);

    CHECK(out.actions[0].kind == action_kind::spawn);
    CHECK(out.actions[0].label == "Run");
    CHECK(out.actions[0].args == std::vector<std::string>{"mpv", "", "/v/a.mkv"});
    CHECK(out.actions[0].cwd == "/v");
    CHECK_FALSE(out.actions[0].sensitive);

    CHECK(out.actions[1].kind == action_kind::copy);
    CHECK(out.actions[1].args == std::vector<std::string>{"secret"});
    CHECK(out.actions[1].cwd.empty());
    CHECK(out.actions[1].sensitive);
}

TEST_CASE("results: image kinds", "[results]") {
    item_image out;
    std::string error;

    REQUIRE(results_copy_image(KBL_IMAGE_TEXT, str_from("\xE2\x82\xAC"), &out, &error));
    CHECK(out == item_image{image_kind::text, "\xE2\x82\xAC"});
    REQUIRE(results_copy_image(KBL_IMAGE_FILE, str_from("/t/a.png"), &out, &error));
    CHECK(out == item_image{image_kind::file, "/t/a.png"});

    // an empty image leaves the fallback whatever its kind
    REQUIRE(results_copy_image(9, str_from(""), &out, &error));
    CHECK(out == item_image{});
}

TEST_CASE("results: action rejections", "[results]") {
    const kbl_str one[] = {str_from("x")};
    const kbl_str two[] = {str_from("x"), str_from("y")};
    const kbl_str empty[] = {str_from("")};

    SECTION("unknown kind") {
        CHECK(action_rejection(make_action(0, one, 1)) == "kind 0 is unknown");
        CHECK(action_rejection(make_action(KBL_ACTION_PROMPT + 1, one, 1)) == "kind 7 is unknown");
    }
    SECTION("spawn without argv") {
        CHECK(action_rejection(make_action(KBL_ACTION_SPAWN, nullptr, 0)) == "args is empty, spawn needs an argv");
    }
    SECTION("spawn with an empty program") {
        CHECK(action_rejection(make_action(KBL_ACTION_SPAWN, empty, 1)) == "args[0] is empty, spawn needs it");
    }
    SECTION("too many arguments") {
        const std::vector<kbl_str> args(KBL_MAX_ARGS + 1, str_from("a"));
        CHECK(
            action_rejection(make_action(KBL_ACTION_SPAWN, args.data(), KBL_MAX_ARGS + 1)) ==
            "args has 4097 entries, the limit is 4096");
    }
    SECTION("payload count") {
        CHECK(action_rejection(make_action(KBL_ACTION_OPEN, two, 2)) == "args has 2 entries, open needs exactly 1");
        CHECK(
            action_rejection(make_action(KBL_ACTION_SET_QUERY, nullptr, 0)) ==
            "args has 0 entries, set_query needs exactly 1");
    }
    SECTION("empty payload") {
        CHECK(action_rejection(make_action(KBL_ACTION_COPY, empty, 1)) == "args[0] is empty, copy needs it");
    }
    SECTION("prompt takes an action id and a prompt text") {
        CHECK(action_rejection(make_action(KBL_ACTION_PROMPT, one, 1)) == "args has 1 entries, prompt needs exactly 2");
        const kbl_str no_text[] = {str_from("unlock"), str_from("")};
        CHECK(action_rejection(make_action(KBL_ACTION_PROMPT, no_text, 2)) == "args[1] is empty, prompt needs it");

        result_action out;
        std::string error;
        REQUIRE(results_copy_action(make_action(KBL_ACTION_PROMPT, two, 2), &out, &error));
        CHECK(out.kind == action_kind::prompt);
        CHECK(out.args == std::vector<std::string>{"x", "y"});
    }
    SECTION("null args") {
        CHECK(action_rejection(make_action(KBL_ACTION_INVOKE, nullptr, 1)) == "args is null with count 1");
    }
    SECTION("missing label") {
        kbl_action action = make_action(KBL_ACTION_OPEN, one, 1);
        action.label = kbl_str{nullptr, 0};
        CHECK(action_rejection(action) == "label is missing");
    }
    SECTION("argument violations") {
        const std::string long_arg(KBL_MAX_STR_LEN + 1, 'a');
        const kbl_str args[] = {str_from("x"), str_from(long_arg), str_from("\xED\xA0\x80")};
        CHECK(
            action_rejection(make_action(KBL_ACTION_SPAWN, args, 2)) ==
            "args[1] is 65537 bytes long, the limit is 65536");
        CHECK(
            action_rejection(make_action(KBL_ACTION_SPAWN, args + 1, 1)) ==
            "args[0] is 65537 bytes long, the limit is 65536");
        const kbl_str invalid[] = {str_from("x"), args[2]};
        CHECK(action_rejection(make_action(KBL_ACTION_SPAWN, invalid, 2)) == "args[1] is not valid UTF-8");
    }
    SECTION("cwd") {
        kbl_action action = make_action(KBL_ACTION_SPAWN, one, 1);
        action.cwd = kbl_str{nullptr, 4};
        CHECK(action_rejection(action) == "cwd is null with length 4");
    }
}

TEST_CASE("results: item rejections", "[results]") {
    const kbl_str one[] = {str_from("x")};

    SECTION("missing key") {
        kbl_item item = make_item(nullptr, 0);
        item.key = kbl_str{"", 0};
        CHECK(item_rejection(item) == "key is missing");
    }
    SECTION("missing title") {
        kbl_item item = make_item(nullptr, 0);
        item.title = kbl_str{nullptr, 0};
        CHECK(item_rejection(item) == "title is missing");
    }
    SECTION("invalid UTF-8 in an optional field") {
        kbl_item item = make_item(nullptr, 0);
        item.subtitle = str_from("\xC0\xAF");
        CHECK(item_rejection(item) == "subtitle is not valid UTF-8");
    }
    SECTION("null string with a length") {
        kbl_item item = make_item(nullptr, 0);
        item.image = kbl_str{nullptr, 2};
        CHECK(item_rejection(item) == "image is null with length 2");
    }
    SECTION("unknown image kind") {
        kbl_item item = make_item(nullptr, 0);
        item.image = str_from("x");
        CHECK(item_rejection(item) == "image kind 0 is unknown");
        item.image_kind = KBL_IMAGE_TEXT + 1;
        CHECK(item_rejection(item) == "image kind 4 is unknown");
    }
    SECTION("relative file image") {
        kbl_item item = make_item(nullptr, 0);
        item.image = str_from("thumbs/a.png");
        item.image_kind = KBL_IMAGE_FILE;
        CHECK(item_rejection(item) == "image is a relative path, a file image needs an absolute one");
    }
    SECTION("text image above its limit") {
        const std::string text(KBL_MAX_TEXT_IMAGE_LEN + 1, 'a');
        kbl_item item = make_item(nullptr, 0);
        item.image = str_from(text);
        item.image_kind = KBL_IMAGE_TEXT;
        CHECK(item_rejection(item) == "image is 65 bytes long, the limit for a text image is 64");
    }
    SECTION("too many actions") {
        const std::vector<kbl_action> actions(KBL_MAX_ACTIONS + 1, make_action(KBL_ACTION_OPEN, one, 1));
        CHECK(
            item_rejection(make_item(actions.data(), KBL_MAX_ACTIONS + 1)) ==
            "actions has 33 entries, the limit is 32");
    }
    SECTION("null actions") {
        CHECK(item_rejection(make_item(nullptr, 2)) == "actions is null with count 2");
    }
    SECTION("an invalid action's error gives its index") {
        const kbl_action actions[] = {make_action(KBL_ACTION_OPEN, one, 1), make_action(9, one, 1)};
        CHECK(item_rejection(make_item(actions, 2)) == "actions[1].kind 9 is unknown");
    }
}

namespace {

item_image icon(std::string name) {
    return item_image{image_kind::icon, std::move(name)};
}

result_item section_item(std::string key, item_image image) {
    result_item item;
    item.title = key;
    item.key = std::move(key);
    item.image = std::move(image);
    return item;
}

} // namespace

TEST_CASE("results: sections apply updates of their generation", "[results]") {
    section s;
    section_change change;
    section_updates updates;
    updates.generation = 3;
    updates.items.push_back(section_item("a", icon("a")));

    SECTION("no generation takes nothing") {
        CHECK_FALSE(results_apply(&s, &updates, &change));
        CHECK(s.items.empty());
    }
    SECTION("another generation is dropped") {
        results_reset(&s, 2);
        CHECK_FALSE(results_apply(&s, &updates, &change));
        CHECK(s.items.empty());
    }
    SECTION("appends and image changes") {
        results_reset(&s, 3);
        CHECK(results_section_empty(s));
        REQUIRE(results_apply(&s, &updates, &change));
        CHECK(change.first_new_item == 0);
        CHECK_FALSE(change.layout);

        section_updates next;
        next.generation = 3;
        next.layout = section_layout::grid;
        next.diagnostics = {"slow"};
        next.items = {section_item("b", {}), section_item("c", {})};
        next.images = {{"a", icon("a2")}, {"c", icon("c")}, {"a", icon("a3")}, {"gone", icon("x")}};
        REQUIRE(results_apply(&s, &next, &change));
        CHECK(change.layout);
        CHECK(change.first_new_diagnostic == 0);
        CHECK(change.first_new_item == 1);
        // c is new, which makes its image part of the insertion
        CHECK(change.images == std::vector<u32>{0});
        CHECK(s.items[0].image == icon("a3"));
        CHECK(s.items[2].image == icon("c"));
        CHECK(s.diagnostics == std::vector<std::string>{"slow"});
        CHECK_FALSE(results_section_empty(s));

        section_updates same;
        same.generation = 3;
        same.layout = section_layout::grid;
        same.images = {{"a", icon("a3")}};
        CHECK_FALSE(results_apply(&s, &same, &change));

        results_reset(&s, 4);
        CHECK(s.layout == section_layout::list);
        CHECK(results_section_empty(s));
    }
}

TEST_CASE("results: a section with only diagnostics is not empty", "[results]") {
    section s;
    results_reset(&s, 1);
    section_updates updates;
    updates.generation = 1;
    updates.diagnostics = {"note"};
    section_change change;
    REQUIRE(results_apply(&s, &updates, &change));
    CHECK_FALSE(results_section_empty(s));
}
