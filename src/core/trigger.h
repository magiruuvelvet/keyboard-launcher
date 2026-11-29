#pragma once

#include "core/config.h"
#include "core/types.h"

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// compiled pattern plus its match data; keeps pcre2.h out of this header
struct trigger_regex;

struct trigger_regex_free final {
    void operator()(trigger_regex *regex) const;
};

struct trigger final {
    trigger_match match = trigger_match::any;
    std::string pattern;
    std::unique_ptr<trigger_regex, trigger_regex_free> regex; // set for regex only
};

struct trigger_error final {
    u32 offset = 0; // bytes into the pattern
    std::string message;
};

// captures[0] is the full query; unset regex groups are empty
struct trigger_hit final {
    u32 trigger_index = 0;
    std::vector<std::string> captures;
};

// false with error for an invalid regex or exhausted memory
bool trigger_compile(const config_trigger &source, trigger *out, trigger_error *error);

// the first matching trigger in declared order; an empty query matches nothing. regex triggers
// reuse their match data, which confines matching to one thread
bool trigger_select(std::span<trigger> triggers, std::string_view query, trigger_hit *out);
