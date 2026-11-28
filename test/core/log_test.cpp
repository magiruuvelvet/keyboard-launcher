#include "core/log.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

namespace {

std::string line_of(std::string_view tag, std::string_view message) {
    std::string out;
    log_format_line(&out, tag, message);
    return out;
}

} // namespace

TEST_CASE("log: line format", "[log]") {
    CHECK(line_of("videos", "thumbnail failed") == "keyboard-launcher: videos: thumbnail failed\n");
    CHECK(line_of("", "config loaded") == "keyboard-launcher: config loaded\n");
    CHECK(line_of("x", "") == "keyboard-launcher: x: \n");
}

TEST_CASE("log: control bytes stay on one line", "[log]") {
    using namespace std::string_view_literals;
    CHECK(line_of("a\nb", "one\ntwo\r\t\x7f"sv) == "keyboard-launcher: a\\x0ab: one\\x0atwo\\x0d\\x09\\x7f\n");
    CHECK(line_of("t", "nul\0byte"sv) == "keyboard-launcher: t: nul\\x00byte\n");
    CHECK(line_of("t", "caf\xc3\xa9") == "keyboard-launcher: t: caf\xc3\xa9\n");
}
