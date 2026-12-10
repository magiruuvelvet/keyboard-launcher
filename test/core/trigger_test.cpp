#include "core/config.h"
#include "core/trigger.h"
#include "core/types.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using strings = std::vector<std::optional<std::string>>;

trigger compile(trigger_match match, std::string_view pattern) {
    config_trigger source;
    source.match = match;
    source.pattern = pattern;
    trigger out;
    trigger_error error;
    const bool ok = trigger_compile(source, &out, &error);
    INFO(error.message);
    REQUIRE(ok);
    return out;
}

// captures of the hit, or an empty list without one
strings select(std::vector<trigger> *triggers, std::string_view query, u32 *index = nullptr) {
    trigger_hit hit;
    if (!trigger_select(*triggers, query, &hit)) {
        return {};
    }
    if (index != nullptr) {
        *index = hit.trigger_index;
    }
    return hit.captures;
}

std::vector<trigger> one(trigger_match match, std::string_view pattern) {
    std::vector<trigger> out;
    out.push_back(compile(match, pattern));
    return out;
}

} // namespace

TEST_CASE("trigger: any matches every non-empty query", "[trigger]") {
    std::vector<trigger> triggers = one(trigger_match::any, "");
    CHECK(select(&triggers, "").empty());
    CHECK(select(&triggers, " ") == strings{" "});
    CHECK(select(&triggers, "abc") == strings{"abc"});
}

TEST_CASE("trigger: prefix is byte-exact and captures the remainder", "[trigger]") {
    std::vector<trigger> triggers = one(trigger_match::prefix, "v ");
    CHECK(select(&triggers, "v alien") == strings{"v alien", "alien"});
    CHECK(select(&triggers, "v ") == strings{"v ", ""});
    CHECK(select(&triggers, "v").empty());
    CHECK(select(&triggers, "V alien").empty());
    CHECK(select(&triggers, " v alien").empty());
    CHECK(select(&triggers, "").empty());
}

TEST_CASE("trigger: regex is anchored at both ends", "[trigger]") {
    std::vector<trigger> quit = one(trigger_match::regex, "quit");
    CHECK(select(&quit, "quit") == strings{"quit"});
    CHECK(select(&quit, "quitx").empty());
    CHECK(select(&quit, "xquit").empty());

    std::vector<trigger> alternation = one(trigger_match::regex, "a|ab");
    CHECK(select(&alternation, "ab") == strings{"ab"});

    std::vector<trigger> dotted = one(trigger_match::regex, "\\.(\\S*)");
    CHECK(select(&dotted, ".") == strings{".", ""});
    CHECK(select(&dotted, ".ste") == strings{".ste", "ste"});
    CHECK(select(&dotted, ".s te").empty());
}

TEST_CASE("trigger: regex captures", "[trigger]") {
    std::vector<trigger> triggers = one(trigger_match::regex, "(a)|(b)(x)?");
    CHECK(select(&triggers, "a") == strings{"a", "a", std::nullopt, std::nullopt});
    CHECK(select(&triggers, "b") == strings{"b", std::nullopt, "b", std::nullopt});
    CHECK(select(&triggers, "bx") == strings{"bx", std::nullopt, "b", "x"});

    // capture 0 stays the full query even when \K moves the match start
    std::vector<trigger> keep = one(trigger_match::regex, "a\\K(b)");
    CHECK(select(&keep, "ab") == strings{"ab", "b"});
}

TEST_CASE("trigger: regex works on code points and tolerates invalid UTF-8", "[trigger]") {
    std::vector<trigger> triggers = one(trigger_match::regex, "(.)(.*)");
    CHECK(select(&triggers, "\xc3\xa9t\xc3\xa9") == strings{"\xc3\xa9t\xc3\xa9", "\xc3\xa9", "t\xc3\xa9"});
    CHECK(select(&triggers, "a\xff").empty());

    std::vector<trigger> prefix = one(trigger_match::prefix, "\xc3");
    CHECK(select(&prefix, "\xc3\xa9") == strings{"\xc3\xa9", "\xa9"});
}

TEST_CASE("trigger: the first match in declared order wins", "[trigger]") {
    std::vector<trigger> triggers;
    triggers.push_back(compile(trigger_match::regex, "help"));
    triggers.push_back(compile(trigger_match::prefix, "h"));
    triggers.push_back(compile(trigger_match::any, ""));

    u32 index = 99;
    CHECK(select(&triggers, "help", &index) == strings{"help"});
    CHECK(index == 0);
    CHECK(select(&triggers, "hello", &index) == strings{"hello", "ello"});
    CHECK(index == 1);
    CHECK(select(&triggers, "x", &index) == strings{"x"});
    CHECK(index == 2);
    CHECK(select(&triggers, "").empty());

    std::vector<trigger> none;
    CHECK(select(&none, "x").empty());
}

TEST_CASE("trigger: invalid regex reports the PCRE2 offset", "[trigger]") {
    for (const auto &[pattern, offset] :
        {std::pair<std::string_view, u32>{"(a", 2}, {"a)", 2}, {"[z-a]", 4}, {"\\C", 2}}) {
        config_trigger source;
        source.match = trigger_match::regex;
        source.pattern = pattern;
        trigger out;
        trigger_error error;
        INFO(pattern);
        CHECK_FALSE(trigger_compile(source, &out, &error));
        CHECK(error.offset == offset);
        CHECK_FALSE(error.message.empty());
    }
}
