#pragma once

#include "core/types.h"

#include <span>
#include <string>
#include <string_view>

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
