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

// the canonical tag, or "<invalid>"
std::string canonical(std::string_view text, bool cut) {
    std::string out = "<invalid>";
    i18n_tag_canonical(text, cut, &out);
    return out;
}

} // namespace

TEST_CASE("i18n: language tags are canonical in case", "[i18n]") {
    for (const bool cut : {false, true}) {
        INFO("cut " << cut);
        CHECK(canonical("DE", cut) == "de");
        CHECK(canonical("pt_br", cut) == "pt-BR");
        CHECK(canonical("ZH-hANT-tw", cut) == "zh-Hant-TW");
        CHECK(canonical("sr_latn", cut) == "sr-Latn");
        CHECK(canonical("es-419", cut) == "es-419");
        CHECK(canonical("fil", cut) == "fil");

        // never a tag, whether cut or not
        CHECK(canonical("", cut) == "<invalid>");
        CHECK(canonical("C", cut) == "<invalid>");
        CHECK(canonical("POSIX", cut) == "<invalid>");
        CHECK(canonical("e1", cut) == "<invalid>");
        CHECK(canonical("-de", cut) == "<invalid>");
        CHECK(canonical("\xc3\xa4\xc3\xa4", cut) == "<invalid>");
    }

    // subtags of wrong length or position, a variant, an encoding
    CHECK(canonical("en-USA", false) == "<invalid>");
    CHECK(canonical("en-US-Latn", false) == "<invalid>");
    CHECK(canonical("de-1996", false) == "<invalid>");
    CHECK(canonical("ca-ES-valencia", false) == "<invalid>");
    CHECK(canonical("de_DE.UTF-8", false) == "<invalid>");
    CHECK(canonical("en-", false) == "<invalid>");

    // a detected tag keeps what fits up to the first misfit
    CHECK(canonical("en-USA", true) == "en");
    CHECK(canonical("en-US-Latn", true) == "en-US");
    CHECK(canonical("de-1996", true) == "de");
    CHECK(canonical("ca-ES-valencia", true) == "ca-ES");
    CHECK(canonical("de_DE.UTF-8", true) == "de");
    CHECK(canonical("en-", true) == "en");
}

TEST_CASE("i18n: the configured language replaces the detected list", "[i18n]") {
    const std::vector<std::string> detected{"en-US", "C", "de_de", "de-DE", "en", "EN-us", "ca-ES-valencia"};
    CHECK(i18n_resolve_languages("", detected) == std::vector<std::string>{"en-US", "de-DE", "en", "ca-ES"});
    CHECK(i18n_resolve_languages("pt-BR", detected) == std::vector<std::string>{"pt-BR"});
    CHECK(i18n_resolve_languages("", {}).empty());
}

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
