#include "core/i18n.h"
#include "core/plugin_abi.h"
#include "core/types.h"

#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view TEST_DOMAIN = "test";

// the result, or "<invalid>" when the message is refused
std::string render(
    std::string_view singular, std::initializer_list<i18n_arg> args = {}, std::string_view plural = {}, u64 count = 0) {
    const std::vector<i18n_arg> list{args};
    i18n_message message;
    message.singular = singular;
    message.plural = plural;
    message.count = count;
    message.args = list;
    std::string out = "stale";
    if (!i18n_translate(TEST_DOMAIN, message, &out)) {
        return out.empty() ? "<invalid>" : "<invalid, not cleared>";
    }
    return out;
}

} // namespace

TEST_CASE("i18n: the source fallback picks one or other by count", "[i18n]") {
    CHECK(render("{count} file", {}, "{count} files", 0) == "0 files");
    CHECK(render("{count} file", {}, "{count} files", 1) == "1 file");
    CHECK(render("{count} file", {}, "{count} files", 18446744073709551615u) == "18446744073709551615 files");
    CHECK(render("one file", {}, "{count} files", 1) == "one file");

    // the count wins over an argument of that name, which only a single form uses
    CHECK(render("{count} file", {{"count", "x"}}, "{count} files", 2) == "2 files");
    CHECK(render("{count} left", {{"count", "x"}}) == "x left");
}

TEST_CASE("i18n: named placeholders", "[i18n]") {
    CHECK(render("{b} before {a}", {{"a", "1"}, {"b", "2"}}) == "2 before 1");
    CHECK(render("{{literal}} {x}", {{"x", "{x}"}}) == "{literal} {x}");
    CHECK(render("no placeholder", {{"unused", "v"}}) == "no placeholder");
    CHECK(render("{a_1}", {{"a_1", "ok"}}) == "ok");
}

TEST_CASE("i18n: faults in a source text stay literal", "[i18n]") {
    CHECK(render("{missing} here") == "{missing} here");
    CHECK(render("{Bad} {a}", {{"a", "1"}}) == "{Bad} 1");
    CHECK(render("open { brace", {}) == "open { brace");
    CHECK(render("close } brace", {}) == "close } brace");
}

TEST_CASE("i18n: invalid messages are refused", "[i18n]") {
    CHECK(render("") == "<invalid>");
    CHECK(render("x", {{"Name", "v"}}) == "<invalid>");
    CHECK(render("x", {{"1a", "v"}}) == "<invalid>");
    CHECK(render("x", {{"", "v"}}) == "<invalid>");

    std::vector<i18n_arg> many(KBL_MAX_MESSAGE_ARGS + 1, i18n_arg{"a", "v"});
    i18n_message message;
    message.singular = "{a}";
    message.args = many;
    std::string out;
    CHECK_FALSE(i18n_translate(TEST_DOMAIN, message, &out));
    many.pop_back();
    message.args = many;
    CHECK(i18n_translate(TEST_DOMAIN, message, &out));
    CHECK(out == "v");
}
