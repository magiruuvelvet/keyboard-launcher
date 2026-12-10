#include "core/i18n.h"

#include "core/log.h"
#include "core/plugin_abi.h"

#include <fmt/format.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

bool name_valid(std::string_view name) {
    if (name.empty() || name[0] < 'a' || name[0] > 'z') {
        return false;
    }
    for (const char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) {
            return false;
        }
    }
    return true;
}

// no catalog format is chosen yet, which leaves every message untranslated
std::optional<std::string_view> lookup(std::string_view, const i18n_message &) {
    return std::nullopt;
}

// the value for a placeholder, nullptr without one. a plural message's count takes precedence
// over an argument of that name
const std::string_view *find_value(
    const i18n_message &message, std::string_view count_text, std::string_view name, std::string_view *scratch) {
    if (!message.plural.empty() && name == "count") {
        *scratch = count_text;
        return scratch;
    }
    for (const i18n_arg &arg : message.args) {
        if (arg.name == name) {
            return &arg.value;
        }
    }
    return nullptr;
}

void note(std::string *fault, std::string text) {
    if (fault->empty()) {
        *fault = std::move(text);
    }
}

// a fault keeps its text literally and describes the first one in fault. values are inserted as
// they are, never scanned
void substitute(
    std::string_view pattern, const i18n_message &message, std::string_view count_text, std::string *out,
    std::string *fault) {
    std::size_t i = 0;
    while (i < pattern.size()) {
        const char c = pattern[i];
        const bool doubled = i + 1 < pattern.size() && pattern[i + 1] == c;
        if (c == '}') {
            if (!doubled) {
                note(fault, "unbalanced '}'");
            }
            out->push_back('}');
            i += doubled ? 2 : 1;
            continue;
        }
        if (c != '{') {
            out->push_back(c);
            ++i;
            continue;
        }
        if (doubled) {
            out->push_back('{');
            i += 2;
            continue;
        }

        const std::size_t close = pattern.find('}', i + 1);
        if (close == std::string_view::npos) {
            note(fault, "unbalanced '{'");
            out->push_back('{');
            ++i;
            continue;
        }
        const std::string_view name = pattern.substr(i + 1, close - i - 1);
        if (!name_valid(name)) {
            note(fault, fmt::format("invalid placeholder '{}'", name));
            out->push_back('{');
            ++i;
            continue;
        }
        std::string_view scratch;
        const std::string_view *value = find_value(message, count_text, name, &scratch);
        if (value == nullptr) {
            note(fault, fmt::format("no argument for '{}'", name));
            out->append(pattern.substr(i, close - i + 1));
        } else {
            out->append(*value);
        }
        i = close + 1;
    }
}

} // namespace

bool i18n_translate(std::string_view domain, const i18n_message &message, std::string *out) {
    out->clear();
    if (message.singular.empty()) {
        log_print(domain, "message discarded: the source text is empty");
        return false;
    }
    if (message.args.size() > KBL_MAX_MESSAGE_ARGS) {
        log_print(
            domain, "message '{}' discarded: {} arguments, the limit is {}", message.singular, message.args.size(),
            +KBL_MAX_MESSAGE_ARGS);
        return false;
    }
    const bool plural = !message.plural.empty();
    for (const i18n_arg &arg : message.args) {
        if (!name_valid(arg.name)) {
            log_print(domain, "message '{}' discarded: invalid argument name '{}'", message.singular, arg.name);
            return false;
        }
        if (plural && arg.name == "count") {
            log_print(domain, "message '{}': argument 'count' ignored, the count takes its place", message.singular);
        }
    }

    // std::to_string doesn't depend on the process locale for integers
    const std::string count_text = plural ? std::to_string(message.count) : std::string{};
    std::string fault;
    if (const std::optional<std::string_view> translated = lookup(domain, message)) {
        substitute(*translated, message, count_text, out, &fault);
        if (fault.empty()) {
            return true;
        }
        log_print(domain, "translation of '{}' discarded: {}", message.singular, fault);
        out->clear();
        fault.clear();
    }

    const std::string_view source = plural && message.count != 1 ? message.plural : message.singular;
    substitute(source, message, count_text, out, &fault);
    if (!fault.empty()) {
        log_print(domain, "source text '{}': {}", source, fault);
    }
    return true;
}

std::string i18n_text(std::string_view domain, std::string_view context, std::string_view text) {
    std::string out;
    if (!text.empty()) {
        i18n_message message;
        message.context = context;
        message.singular = text;
        i18n_translate(domain, message, &out);
    }
    return out;
}
