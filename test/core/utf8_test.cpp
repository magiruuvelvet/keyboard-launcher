#include "core/utf8.h"

#include <catch2/catch_test_macros.hpp>

#include <string_view>

using namespace std::string_view_literals;

TEST_CASE("utf8: valid sequences", "[utf8]") {
    CHECK(utf8_valid(""));
    CHECK(utf8_valid("plain ascii"));
    CHECK(utf8_valid("\0"sv));
    CHECK(utf8_valid("\xc3\xa4"));         // U+00E4
    CHECK(utf8_valid("\xe2\x82\xac"));     // U+20AC
    CHECK(utf8_valid("\xed\x9f\xbf"));     // U+D7FF
    CHECK(utf8_valid("\xee\x80\x80"));     // U+E000
    CHECK(utf8_valid("\xf0\x9f\x8e\xac")); // U+1F3AC
    CHECK(utf8_valid("\xf4\x8f\xbf\xbf")); // U+10FFFF
}

TEST_CASE("utf8: invalid sequences", "[utf8]") {
    CHECK_FALSE(utf8_valid("\x80"));             // lone continuation
    CHECK_FALSE(utf8_valid("\xc0\xaf"));         // overlong
    CHECK_FALSE(utf8_valid("\xc1\xbf"));         // overlong
    CHECK_FALSE(utf8_valid("\xe0\x9f\xbf"));     // overlong
    CHECK_FALSE(utf8_valid("\xf0\x8f\xbf\xbf")); // overlong
    CHECK_FALSE(utf8_valid("\xed\xa0\x80"));     // surrogate
    CHECK_FALSE(utf8_valid("\xf4\x90\x80\x80")); // above U+10FFFF
    CHECK_FALSE(utf8_valid("\xf5\x80\x80\x80"));
    CHECK_FALSE(utf8_valid("\xff"));
    CHECK_FALSE(utf8_valid("\xc3"));     // truncated
    CHECK_FALSE(utf8_valid("\xe2\x82")); // truncated
    CHECK_FALSE(utf8_valid("\xe2\x28\xa1"));
    CHECK_FALSE(utf8_valid("ok\xc3("));
}
