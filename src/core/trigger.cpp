#include "core/trigger.h"

#include <fmt/format.h>
#include <pcre2.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct trigger_regex final {
    pcre2_code *code;
    pcre2_match_data *match_data;
};

void trigger_regex_free::operator()(trigger_regex *regex) const {
    pcre2_match_data_free(regex->match_data);
    pcre2_code_free(regex->code);
    delete regex;
}

namespace {

// \C can split a UTF-8 sequence, which would hand plugins a capture that is not valid UTF-8
constexpr u32 REGEX_OPTIONS =
    PCRE2_UTF | PCRE2_ANCHORED | PCRE2_ENDANCHORED | PCRE2_MATCH_INVALID_UTF | PCRE2_NEVER_BACKSLASH_C;

void set_error(int code, PCRE2_SIZE offset, trigger_error *error) {
    PCRE2_UCHAR buffer[256];

    const int len = pcre2_get_error_message(code, buffer, sizeof(buffer));
    error->offset = static_cast<u32>(std::min<PCRE2_SIZE>(offset, UINT32_MAX));
    if (len < 0) {
        error->message = fmt::format("PCRE2 error {}", code);
        return;
    }

    // PCRE2_UCHAR is the 8-bit code unit, the message is plain ASCII
    error->message.assign(reinterpret_cast<const char *>(buffer), static_cast<std::size_t>(len));
}

PCRE2_SPTR subject(std::string_view text) {
    // same bytes, viewed as PCRE2's unsigned 8-bit code units
    return reinterpret_cast<PCRE2_SPTR>(text.data());
}

bool match_regex(trigger_regex *regex, std::string_view query, std::vector<std::optional<std::string>> *captures) {
    const int rc = pcre2_match(regex->code, subject(query), query.size(), 0, 0, regex->match_data, nullptr);

    // negative is no match or a matching error such as a hit limit. both select nothing
    if (rc < 0) {
        return false;
    }

    const u32 pairs = pcre2_get_ovector_count(regex->match_data);
    const PCRE2_SIZE *ovector = pcre2_get_ovector_pointer(regex->match_data);
    captures->clear();
    captures->emplace_back(query);

    for (u32 i = 1; i < pairs; ++i) {
        const PCRE2_SIZE start = ovector[2 * i];
        const PCRE2_SIZE end = ovector[2 * i + 1];
        if (start == PCRE2_UNSET || end < start || end > query.size()) {
            captures->emplace_back(std::nullopt);
        } else {
            captures->emplace_back(query.substr(start, end - start));
        }
    }

    return true;
}

} // namespace

bool trigger_compile(const config_trigger &source, trigger *out, trigger_error *error) {
    trigger compiled;
    compiled.match = source.match;
    compiled.pattern = source.pattern;

    if (source.match == trigger_match::regex) {
        int code = 0;
        PCRE2_SIZE offset = 0;
        pcre2_code *re =
            pcre2_compile(subject(source.pattern), source.pattern.size(), REGEX_OPTIONS, &code, &offset, nullptr);

        if (re == nullptr) {
            set_error(code, offset, error);
            return false;
        }

        // pcre2_match runs JIT code only when it exists, which makes a JIT failure harmless
        pcre2_jit_compile(re, PCRE2_JIT_COMPLETE);
        pcre2_match_data *match_data = pcre2_match_data_create_from_pattern(re, nullptr);
        trigger_regex *regex = match_data == nullptr ? nullptr : new (std::nothrow) trigger_regex{re, match_data};

        if (regex == nullptr) {
            pcre2_match_data_free(match_data);
            pcre2_code_free(re);
            set_error(PCRE2_ERROR_NOMEMORY, 0, error);
            return false;
        }

        compiled.regex.reset(regex);
    }

    *out = std::move(compiled);
    return true;
}

bool trigger_select(std::span<trigger> triggers, std::string_view query, trigger_hit *out) {
    if (query.empty()) {
        return false;
    }

    for (std::size_t i = 0; i < triggers.size(); ++i) {
        trigger &t = triggers[i];
        bool matched = false;

        switch (t.match) {
            case trigger_match::any:
                out->captures.assign(1, std::string{query});
                matched = true;
                break;
            case trigger_match::prefix:
                if (query.starts_with(t.pattern)) {
                    out->captures.assign(1, std::string{query});
                    out->captures.emplace_back(query.substr(t.pattern.size()));
                    matched = true;
                }
                break;
            case trigger_match::regex:
                matched = t.regex != nullptr && match_regex(t.regex.get(), query, &out->captures);
                break;
            default:
                break;
        }

        if (matched) {
            out->trigger_index = static_cast<u32>(i);
            return true;
        }
    }

    return false;
}
