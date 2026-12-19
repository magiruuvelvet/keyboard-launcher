#include "core/plugin_loader.h"
#include "core/results.h"
#include "core/types.h"
#include "plugin_abi.h"
#include "test_plugin.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using recorder = test_recorder;

// one query with capture 1 set to text, or unset. an empty mode leaves the setting out
recorder run(std::optional<std::string_view> text, std::string_view mode = {}, u32 item_cap = 100) {
    recorder rec;
    rec.plugin = "unicode";
    if (!mode.empty()) {
        rec.settings.emplace_back("mode", mode);
    }
    rec.item_cap = item_cap;
    test_run_plugin_query(&rec, text);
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
    CHECK(actions("0041") == std::vector<std::string>{"Copy character=A", "Copy name=U+0041 LATIN CAPITAL LETTER A"});
    CHECK(
        actions("0301") ==
        std::vector<std::string>{"Copy character=\xCC\x81", "Copy name=U+0301 COMBINING ACUTE ACCENT"});
    CHECK(actions("D800") == std::vector<std::string>{"Copy name=U+D800 <surrogate-D800>"});
    CHECK(actions("0000") == std::vector<std::string>{"Copy name=U+0000 NULL"});
}

TEST_CASE("unicode: an unknown mode fails create", "[plugins][unicode]") {
    recorder rec;
    rec.plugin = "unicode";
    rec.settings.emplace_back("mode", "names");
    CHECK(test_plugin_create_fails(&rec));
}

TEST_CASE("unicode: name mode", "[plugins][unicode]") {
    SECTION("equal ranks follow code point order, control aliases included") {
        // LOW LINE and VERTICAL LINE lie between the aliases of U+000B and U+0085, all with LINE as a word
        const std::vector<std::string> keys = keys_of(run("line", "name"));
        REQUIRE(keys.size() > 6);
        CHECK(
            std::vector<std::string>(keys.begin(), keys.begin() + 6) ==
            std::vector<std::string>{"U+000A", "U+000B", "U+005F", "U+007C", "U+0085", "U+008A"});
    }
    SECTION("a whole word beats earlier substring matches at the cap") {
        // the alias START OF HEADING holds AT first, COMMERCIAL AT is the first whole word
        CHECK(keys_of(run("at", "name", 1)) == std::vector<std::string>{"U+0040"});
    }
    SECTION("a word prefix beats earlier substring matches") {
        // EXCLAMATION MARK holds ARK first, and no name has it as a whole word
        const recorder rec = run("ark", "name", 1);
        REQUIRE(rec.items.size() == 1);
        CHECK(rec.items[0].title == "SAMARITAN PUNCTUATION ARKAANU");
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

TEST_CASE("unicode: character mode", "[plugins][unicode]") {
    SECTION("every code point in input order, repeats dropped") {
        CHECK(keys_of(run("aba", "character")) == std::vector<std::string>{"U+0061", "U+0062"});
    }
    SECTION("a sequence is listed as its code points") {
        // U+1F44D THUMBS UP SIGN, then U+1F3FD EMOJI MODIFIER FITZPATRICK TYPE-4
        const recorder rec = run("\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD", "character");
        CHECK(keys_of(rec) == std::vector<std::string>{"U+1F44D", "U+1F3FD"});
        REQUIRE(rec.items.size() == 2);
        CHECK(rec.items[0].title == "THUMBS UP SIGN");
    }
    SECTION("spaces are looked up verbatim") {
        CHECK(keys_of(run(" x ", "character")) == std::vector<std::string>{"U+0020", "U+0078"});
    }
    SECTION("items stop at the cap") {
        CHECK(run("abcdef", "character", 3).items.size() == 3);
    }
    SECTION("an empty or unset capture yields nothing") {
        CHECK(run("", "character").items.empty());
        CHECK(run(std::nullopt, "character").items.empty());
    }
}
