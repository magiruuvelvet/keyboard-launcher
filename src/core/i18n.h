#pragma once

#include "core/types.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

// the translation namespace of the host and the built-in sources. plugin instances use their
// descriptor id
constexpr std::string_view I18N_HOST_DOMAIN = "keyboard-launcher";

struct i18n_arg final {
    std::string_view name;
    std::string_view value;
};

// plural is empty for a message with a single form, which leaves count unused. otherwise the
// singular serves a count of 1, the plural every other count, and {count} stands for the count
struct i18n_message final {
    std::string_view context;
    std::string_view singular;
    std::string_view plural;
    u64 count = 0;
    std::span<const i18n_arg> args;
};

// translates message within domain into out and replaces its {name} placeholders. false with an
// empty out for an empty singular, an invalid argument name or more than KBL_MAX_MESSAGE_ARGS
// arguments. faults in a source text stay as literal text. every fault is logged under domain
bool i18n_translate(std::string_view domain, const i18n_message &message, std::string *out);

// a single form without placeholders. empty text stays empty
std::string i18n_text(std::string_view domain, std::string_view context, std::string_view text);

// a language of 2 or 3 letters, an optional script of 4 letters and an optional region of 2
// letters or 3 digits, separated by '-' or '_', in any case. out receives the canonical tag:
// language lowercase, script with an uppercase first letter, region uppercase. trailing subtags
// that fit none of these fail the tag, or are dropped with cut
bool i18n_tag_canonical(std::string_view text, bool cut, std::string *out);

// the preferred languages. configured is a canonical tag that replaces the whole list, or empty
// to take detected, the toolkit's list, cut to canonical tags with misfits and repeats dropped
std::vector<std::string> i18n_resolve_languages(std::string_view configured, std::span<const std::string> detected);
