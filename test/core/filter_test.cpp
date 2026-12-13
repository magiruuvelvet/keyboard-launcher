#include "core/filter.h"
#include "core/plugin_abi.h"
#include "core/str.h"
#include "core/types.h"

#include <catch2/catch_test_macros.hpp>

#include <iterator>
#include <string_view>

namespace {

bool matches(std::string_view filter, std::string_view a, std::string_view b) {
    const kbl_str fields[] = {str_from(a), str_from(b)};
    return filter_match(str_from(filter), fields, static_cast<u32>(std::size(fields)));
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

TEST_CASE("filter: null strings count as empty", "[filter]") {
    const kbl_str fields[] = {kbl_str{nullptr, 4}, str_from("abc")};
    CHECK(filter_match(kbl_str{nullptr, 3}, fields, 2));
    CHECK(filter_match(str_from("b"), fields, 2));
    CHECK_FALSE(filter_match(str_from("d"), fields, 2));
    CHECK_FALSE(filter_match(str_from("a"), nullptr, 5));
}
