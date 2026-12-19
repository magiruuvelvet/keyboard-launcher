#include "core/filter.h"
#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"

#include <catch2/catch_test_macros.hpp>

#include <iterator>
#include <string>
#include <string_view>

namespace {

bool matches(std::string_view filter, std::string_view a, std::string_view b) {
    const kbl_str fields[] = {str_from(a), str_from(b)};
    return filter_match(str_from(filter), fields, static_cast<u32>(std::size(fields)));
}

// whole words and word prefixes, joined as "w/p" for compact checks
std::string ranked(std::string_view filter, std::string_view a, std::string_view b = {}) {
    const kbl_str fields[] = {str_from(a), str_from(b)};
    kbl_filter_rank rank{99, 99};
    REQUIRE(filter_rank(str_from(filter), fields, static_cast<u32>(std::size(fields)), &rank));
    return std::to_string(rank.whole_words) + "/" + std::to_string(rank.word_prefixes);
}

} // namespace

TEST_CASE("filter: every term occurs in one of the fields", "[filter]") {
    CHECK(matches("enc LIVE", "Concerts", "Live Encore"));
    CHECK(matches(" \tcon\nlive ", "Concerts", "Live Encore"));
    CHECK_FALSE(matches("encore3", "Concerts", "Live Encore"));
    CHECK_FALSE(matches("certsLive", "Concerts", "Live Encore"));
}

TEST_CASE("filter: only ASCII letters fold", "[filter]") {
    // U+00E9 and U+00C9, small and capital e with acute
    CHECK(matches("caf\xc3\xa9", "CAF\xc3\xa9", ""));
    CHECK_FALSE(matches("CAF\xc3\x89", "caf\xc3\xa9", ""));
}

TEST_CASE("filter: a filter without terms matches everything", "[filter]") {
    CHECK(matches("", "", ""));
    CHECK(matches(" \t", "", ""));
    CHECK(filter_match(str_from(" "), nullptr, 0));
    CHECK_FALSE(filter_match(str_from("a"), nullptr, 0));
}

TEST_CASE("filter: rank counts each term by its best occurrence", "[filter]") {
    SECTION("whole word beats word prefix beats substring") {
        CHECK(ranked("cat SM fa ning", "GRINNING CAT FACE WITH SMILING EYES") == "1/2");
        CHECK(ranked("at", "concatenate at") == "1/0");
        CHECK(ranked("con", "concatenate") == "0/1");
    }
    SECTION("the best occurrence across all fields counts") {
        CHECK(ranked("cat", "concatenate", "cat food") == "1/0");
        CHECK(ranked("cat", "catalog", "concatenate") == "0/1");
    }
    SECTION("field edges, ASCII whitespace and punctuation bound words, other bytes don't") {
        CHECK(ranked("minus", "HYPHEN-MINUS") == "1/0");
        CHECK(ranked("min", "(min)", "x\tminute") == "1/0");
        // U+00E9 small e with acute
        CHECK(ranked("x", "\xc3\xa9x") == "0/0");
        CHECK(ranked("caf", "caf\xc3\xa9") == "0/1");
    }
    SECTION("matches exactly when filter match does") {
        CHECK_FALSE(filter_rank(str_from("cat dog"), nullptr, 0, nullptr));
        const kbl_str field = str_from("cat");
        CHECK_FALSE(filter_rank(str_from("cat dog"), &field, 1, nullptr));
    }
    SECTION("a filter without terms matches with both counts at 0") {
        CHECK(ranked(" \t", "cat") == "0/0");
        kbl_filter_rank rank{99, 99};
        CHECK(filter_rank(str_from(""), nullptr, 0, &rank));
        CHECK(rank.whole_words == 0);
        CHECK(rank.word_prefixes == 0);
    }
}

TEST_CASE("filter: null strings count as empty", "[filter]") {
    const kbl_str fields[] = {kbl_str{nullptr, 4}, str_from("abc")};
    CHECK(filter_match(kbl_str{nullptr, 3}, fields, 2));
    CHECK(filter_match(str_from("b"), fields, 2));
    CHECK_FALSE(filter_match(str_from("d"), fields, 2));
    CHECK_FALSE(filter_match(str_from("a"), nullptr, 5));
}
