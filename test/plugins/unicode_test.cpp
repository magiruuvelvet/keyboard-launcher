#include "core/filter.h"
#include "core/i18n.h"
#include "core/plugin_abi.h"
#include "core/plugin_loader.h"
#include "core/results.h"
#include "core/str.h"
#include "core/types.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct recorder final {
    std::string_view mode; // empty leaves the setting out
    u32 item_cap = 100;
    std::vector<result_item> items;
    std::vector<std::string> diagnostics;
    std::vector<std::string> errors; // why the host would drop an item
};

// the instance token is the test's recorder, which the plugin passes back without dereferencing
recorder *recorder_of(kbl_instance *instance) {
    return reinterpret_cast<recorder *>(instance);
}

// the services the plugin may call. translate follows the host's contract without catalogs
kbl_host make_host() {
    kbl_host host{};
    host.log = +[](kbl_instance *, kbl_str) {
    };
    // a string literal carries the NUL the host guarantees
    host.setting = +[](kbl_instance *instance, kbl_str key, u32 index, kbl_str *out) {
        const std::string_view mode = recorder_of(instance)->mode;
        if (str_view(key) != "mode" || index != 0 || mode.empty()) {
            return false;
        }
        *out = str_from(mode);
        return true;
    };
    host.item_cap = +[](kbl_instance *instance) {
        return recorder_of(instance)->item_cap;
    };
    host.is_canceled = +[](kbl_instance *, u64) {
        return false;
    };
    host.filter_match = filter_match;
    host.push_items = +[](kbl_instance *instance, u64, const kbl_item *items, u32 count) {
        for (u32 i = 0; i < count; ++i) {
            result_item item;
            std::string error;
            if (results_copy_item(items[i], &item, &error)) {
                recorder_of(instance)->items.push_back(std::move(item));
            } else {
                recorder_of(instance)->errors.push_back(std::move(error));
            }
        }
    };
    host.diagnostic = +[](kbl_instance *instance, u64, kbl_str message) {
        recorder_of(instance)->diagnostics.emplace_back(str_view(message));
    };
    host.translate = +[](kbl_instance *, const kbl_message *message, char *out, std::size_t capacity) -> std::size_t {
        std::vector<i18n_arg> args;
        for (u32 i = 0; i < message->arg_count; ++i) {
            args.push_back(i18n_arg{str_view(message->args[i].name), str_view(message->args[i].value)});
        }
        i18n_message copied;
        copied.context = str_view(message->context);
        copied.singular = str_view(message->singular);
        copied.plural = str_view(message->plural);
        copied.count = message->count;
        copied.args = args;
        std::string result;
        if (!i18n_translate("unicode", copied, &result)) {
            result.clear();
        }
        if (out != nullptr && capacity > result.size()) {
            std::memcpy(out, result.data(), result.size() + 1);
        }
        return result.size();
    };
    return host;
}

const kbl_plugin *load_plugin(plugin_module *module) {
    const std::vector<std::string> dirs{KBD_LAUNCHER_TEST_BUNDLED_PLUGIN_DIR};
    std::string error;
    REQUIRE(plugin_load(dirs, "unicode", module, &error));
    return module->descriptor;
}

// one query with capture 1 set to text, or unset
recorder run(std::optional<std::string_view> text, std::string_view mode = {}, u32 item_cap = 100) {
    plugin_module module;
    const kbl_plugin *plugin = load_plugin(&module);

    recorder rec;
    rec.mode = mode;
    rec.item_cap = item_cap;
    const kbl_host host = make_host();
    void *state = nullptr;
    REQUIRE(plugin->create(&host, reinterpret_cast<kbl_instance *>(&rec), &state));

    const std::string capture{text.value_or("")};
    const kbl_str captures[] = {str_from(capture), str_from(capture)};
    const bool capture_set[] = {true, text.has_value()};
    const kbl_match match{str_from(capture), 0, captures, capture_set, 2};
    plugin->query(state, 1, &match);
    plugin->destroy(state);

    CHECK(rec.errors.empty());
    return rec;
}

std::vector<std::string> keys_of(const recorder &rec) {
    std::vector<std::string> out;
    for (const result_item &item : rec.items) {
        out.push_back(item.key);
    }
    return out;
}

// the single item of a query that must yield one
result_item item_for(std::string_view digits) {
    const recorder rec = run(digits);
    CHECK(rec.diagnostics.empty());
    REQUIRE(rec.items.size() == 1);
    return rec.items[0];
}

} // namespace

TEST_CASE("unicode: hex digits", "[plugins][unicode]") {
    SECTION("an empty or unset capture yields nothing") {
        const recorder empty = run("");
        CHECK(empty.items.empty());
        CHECK(empty.diagnostics.empty());
        const recorder unset = run(std::nullopt);
        CHECK(unset.items.empty());
        CHECK(unset.diagnostics.empty());
    }
    SECTION("rejected digits report a diagnostic and yield no item") {
        const auto rejected = [](std::string_view digits) {
            const recorder rec = run(digits);
            CHECK(rec.items.empty());
            REQUIRE(rec.diagnostics.size() == 1);
            return rec.diagnostics[0];
        };
        CHECK(rejected("4g") == "U+4g holds a character that is not a hexadecimal digit");
        CHECK(rejected("0000041") == "U+0000041 has more than six hexadecimal digits");
        CHECK(rejected("110000") == "U+110000 lies beyond U+10FFFF, the last code point");
    }
    SECTION("key and subtitle are the normalized notation") {
        CHECK(item_for("aC00").key == "U+AC00");
        CHECK(item_for("000041").key == "U+0041");
        const result_item last = item_for("10ffff");
        CHECK(last.key == "U+10FFFF");
        CHECK(last.subtitle == "U+10FFFF");
    }
}

TEST_CASE("unicode: the title is the name, then the control alias, then the label", "[plugins][unicode]") {
    CHECK(item_for("0041").title == "LATIN CAPITAL LETTER A");
    CHECK(item_for("AC00").title == "HANGUL SYLLABLE GA");
    CHECK(item_for("0009").title == "CHARACTER TABULATION");
    CHECK(item_for("0080").title == "<control-0080>");
    CHECK(item_for("E000").title == "<private-use-E000>");
    CHECK(item_for("D800").title == "<surrogate-D800>");
    CHECK(item_for("FDD0").title == "<noncharacter-FDD0>");
    CHECK(item_for("0378").title == "<reserved-0378>");
}

TEST_CASE("unicode: printable code points show a text image", "[plugins][unicode]") {
    CHECK(item_for("0041").image == item_image{image_kind::text, "A"});
    // U+25CC DOTTED CIRCLE, then U+0301 COMBINING ACUTE ACCENT
    CHECK(item_for("0301").image == item_image{image_kind::text, "\xE2\x97\x8C\xCC\x81"});
    CHECK(item_for("0020").image == item_image{});
    CHECK(item_for("0009").image == item_image{});
}

TEST_CASE("unicode: copy actions", "[plugins][unicode]") {
    const auto actions = [](std::string_view digits) {
        std::vector<std::string> out;
        for (const result_action &action : item_for(digits).actions) {
            CHECK(action.kind == action_kind::copy);
            out.push_back(action.label + "=" + action.args.at(0));
        }
        return out;
    };
    CHECK(actions("0041") == std::vector<std::string>{"Copy character=A", "Copy name=LATIN CAPITAL LETTER A"});
    CHECK(actions("0301") == std::vector<std::string>{"Copy character=\xCC\x81", "Copy name=COMBINING ACUTE ACCENT"});
    CHECK(actions("D800") == std::vector<std::string>{"Copy name=<surrogate-D800>"});
    CHECK(actions("0000") == std::vector<std::string>{"Copy name=NULL"});
}

TEST_CASE("unicode: an unknown mode fails create", "[plugins][unicode]") {
    plugin_module module;
    const kbl_plugin *plugin = load_plugin(&module);
    recorder rec;
    rec.mode = "names";
    const kbl_host host = make_host();
    void *state = nullptr;
    CHECK_FALSE(plugin->create(&host, reinterpret_cast<kbl_instance *>(&rec), &state));
}

TEST_CASE("unicode: name mode", "[plugins][unicode]") {
    SECTION("names and control aliases match in code point order") {
        // LOW LINE and VERTICAL LINE lie between the aliases of U+000B and U+0085
        const std::vector<std::string> keys = keys_of(run("line", "name"));
        REQUIRE(keys.size() > 6);
        CHECK(
            std::vector<std::string>(keys.begin(), keys.begin() + 6) ==
            std::vector<std::string>{"U+000A", "U+000B", "U+005F", "U+007C", "U+0085", "U+008A"});
    }
    SECTION("every term occurs in the title") {
        const recorder rec = run("Smiling CAT", "name");
        REQUIRE_FALSE(rec.items.empty());
        CHECK(rec.items[0].title == "GRINNING CAT FACE WITH SMILING EYES");
        for (const result_item &item : rec.items) {
            CHECK(item.title.find("SMILING") != std::string::npos);
            CHECK(item.title.find("CAT") != std::string::npos);
        }
    }
    SECTION("items stop at the cap") {
        CHECK(run("letter", "name", 3).items.size() == 3);
    }
    SECTION("a filter without terms yields nothing") {
        CHECK(run(" ", "name").items.empty());
        CHECK(run(std::nullopt, "name").items.empty());
    }
    SECTION("code point labels never match") {
        CHECK(run("private-use", "name").items.empty());
    }
}
