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

TEST_CASE("filter: terms match non-overlapping occurrences", "[filter]") {
    SECTION("a repeated term requires as many occurrences") {
        CHECK(matches("cat", "cat cat", ""));
        CHECK(matches("cat CAT", "cat cat", ""));
        CHECK_FALSE(matches("cat CAT cat", "cat cat", ""));
        CHECK_FALSE(matches("aa aa", "aaa", ""));
    }
    SECTION("different terms don't share text") {
        CHECK(matches("trail bl", "TrailBlazer", ""));
        CHECK_FALSE(matches("trail bl tra", "TrailBlazer", ""));
    }
    SECTION("occurrences in all fields count") {
        CHECK(matches("cat cat", "cat", "cat"));
        CHECK_FALSE(matches("cat cat cat", "cat", "cat"));
    }
    SECTION("the term order doesn't change the result") {
        CHECK(matches("an na", "banana", ""));
        CHECK(matches("na an", "banana", ""));
    }
}

TEST_CASE("filter: terms and fields compare after Unicode simple case folding", "[filter]") {
    // цвет and Цвет
    CHECK(matches("\xd1\x86\xd0\xb2\xd0\xb5\xd1\x82", "\xd0\xa6\xd0\xb2\xd0\xb5\xd1\x82", ""));
    // äpfel and Äpfel
    CHECK(matches("\xc3\xa4pfel", "\xc3\x84PFEL", ""));
    CHECK(matches("\xc3\x84pfel", "\xc3\xa4pfel", ""));
    // U+212A KELVIN SIGN folds to k, in the filter and in a field
    CHECK(matches("\xe2\x84\xaa", "K", ""));
    CHECK(matches("k", "\xe2\x84\xaa", ""));
    // U+1E9E capital sharp s folds to ß (status S), ß never to ss (status F)
    CHECK(matches(
        "stra\xc3\x9f"
        "e",
        "STRA\xe1\xba\x9e"
        "E",
        ""));
    CHECK_FALSE(matches(
        "stra\xc3\x9f"
        "e",
        "STRASSE", ""));
    CHECK_FALSE(matches(
        "strasse",
        "STRA\xc3\x9f"
        "E",
        ""));
}

TEST_CASE("filter: bytes outside valid UTF-8 compare exactly", "[filter]") {
    CHECK(matches(
        "\xff",
        "A\xff"
        "B",
        ""));
    CHECK_FALSE(matches("\xff", "\xfe", ""));
    // folding continues around them
    CHECK(matches("a\xff\xc3\xa4", "A\xff\xc3\x84", ""));
}

TEST_CASE("filter: White_Space characters separate terms", "[filter]") {
    // U+3000 ideographic space and U+00A0 no-break space
    CHECK(matches("enc\xe3\x80\x80live", "Concerts", "Live Encore"));
    CHECK(matches("enc\xc2\xa0live", "Concerts", "Live Encore"));
    CHECK(matches("\xe3\x80\x80\xc2\xa0", "", ""));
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
    SECTION("terms don't share an occurrence") {
        CHECK(ranked("cat cat", "cat catalog") == "1/1");
        CHECK(ranked("a-b a b", "a-b a xb") == "2/0");
    }
    SECTION("field edges, White_Space, Unicode punctuation and ASCII punctuation bound words") {
        CHECK(ranked("minus", "HYPHEN-MINUS") == "1/0");
        CHECK(ranked("min", "(min)", "x\tminute") == "1/0");
        CHECK(ranked("a", "$a|") == "1/0");
        // «Цвет» against цвет
        CHECK(ranked("\xd1\x86\xd0\xb2\xd0\xb5\xd1\x82", "\xc2\xab\xd0\xa6\xd0\xb2\xd0\xb5\xd1\x82\xc2\xbb") == "1/0");
        // 色、形 and 色 U+3000 形
        CHECK(ranked("\xe8\x89\xb2 \xe5\xbd\xa2", "\xe8\x89\xb2\xe3\x80\x81\xe5\xbd\xa2") == "2/0");
        CHECK(ranked("\xe5\xbd\xa2", "\xe8\x89\xb2\xe3\x80\x80\xe5\xbd\xa2") == "1/0");
    }
    SECTION("letters, non-ASCII symbols and bytes outside valid UTF-8 belong to words") {
        // U+00E9 small e with acute
        CHECK(ranked("x", "\xc3\xa9x") == "0/0");
        CHECK(ranked("caf", "caf\xc3\xa9") == "0/1");
        // U+20AC euro sign, general category Sc
        CHECK(
            ranked(
                "a", "\xe2\x82\xac"
                     "a") == "0/0");
        CHECK(
            ranked(
                "a", "\xff"
                     "a\xff") == "0/0");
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
