#include "core/filter.h"

#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"

#include <cstddef>
#include <cstring>
#include <string_view>

namespace {

enum term_tier {
    TIER_ABSENT,
    TIER_SUBSTRING,
    TIER_WORD_PREFIX,
    TIER_WHOLE_WORD,
};

// plugin strings may carry a null pointer with a length
std::string_view safe_view(kbl_str str) {
    return str.ptr != nullptr ? std::string_view{str.ptr, str.len} : std::string_view{};
}

constexpr bool ascii_punctuation(char c) {
    return (c >= '!' && c <= '/') || (c >= ':' && c <= '@') || (c >= '[' && c <= '`') || (c >= '{' && c <= '~');
}

constexpr bool word_boundary(char c) {
    return str_ascii_space(c) || ascii_punctuation(c);
}

// the term's first character is already known to match
bool rest_equal_folded_at(std::string_view text, std::size_t start, std::string_view term) {
    for (std::size_t i = 1; i < term.size(); ++i) {
        if (str_ascii_lower(text[start + i]) != str_ascii_lower(term[i])) {
            return false;
        }
    }
    return true;
}

// the first position in [from, last] holding lower or upper, npos for none. memchr skips the
// positions that can't start a match far faster than a per-character comparison
std::size_t next_candidate(std::string_view text, std::size_t from, std::size_t last, char lower, char upper) {
    if (from > last) {
        return std::string_view::npos;
    }
    const char *base = text.data() + from;
    const std::size_t len = last - from + 1;
    const char *found = static_cast<const char *>(std::memchr(base, lower, len));
    if (upper != lower) {
        // only the span before the first lower can hold an earlier upper
        const std::size_t span = found != nullptr ? static_cast<std::size_t>(found - base) : len;
        const char *other = static_cast<const char *>(std::memchr(base, upper, span));
        if (other != nullptr) {
            found = other;
        }
    }
    return found != nullptr ? static_cast<std::size_t>(found - text.data()) : std::string_view::npos;
}

term_tier best_tier(std::string_view text, std::string_view term) {
    term_tier best = TIER_ABSENT;
    if (term.empty() || term.size() > text.size()) {
        return best;
    }
    const char lower = str_ascii_lower(term[0]);
    const char upper = str_ascii_upper(term[0]);
    const std::size_t last = text.size() - term.size();
    for (std::size_t start = next_candidate(text, 0, last, lower, upper); start != std::string_view::npos;
        start = next_candidate(text, start + 1, last, lower, upper)) {
        if (!rest_equal_folded_at(text, start, term)) {
            continue;
        }
        const std::size_t end = start + term.size();
        const bool starts_word = start == 0 || word_boundary(text[start - 1]);
        const bool ends_word = end == text.size() || word_boundary(text[end]);
        const term_tier tier = !starts_word ? TIER_SUBSTRING : ends_word ? TIER_WHOLE_WORD : TIER_WORD_PREFIX;
        if (tier > best) {
            best = tier;
        }
        if (best == TIER_WHOLE_WORD) {
            break;
        }
    }
    return best;
}

bool filter_walk(kbl_str filter, const kbl_str *fields, u32 count, kbl_filter_rank *rank) {
    const std::string_view text = safe_view(filter);
    if (fields == nullptr) {
        count = 0;
    }
    kbl_filter_rank counts{};
    std::size_t pos = 0;
    while (pos < text.size()) {
        if (str_ascii_space(text[pos])) {
            ++pos;
            continue;
        }
        std::size_t end = pos;
        while (end < text.size() && !str_ascii_space(text[end])) {
            ++end;
        }

        const std::string_view term = text.substr(pos, end - pos);
        term_tier best = TIER_ABSENT;
        // a match needs no tier beyond presence
        const term_tier enough = rank != nullptr ? TIER_WHOLE_WORD : TIER_SUBSTRING;
        for (u32 i = 0; i < count && best < enough; ++i) {
            const term_tier tier = best_tier(safe_view(fields[i]), term);
            if (tier > best) {
                best = tier;
            }
        }
        switch (best) {
            case TIER_WHOLE_WORD:
                ++counts.whole_words;
                break;
            case TIER_WORD_PREFIX:
                ++counts.word_prefixes;
                break;
            case TIER_SUBSTRING:
                break;
            case TIER_ABSENT:
            default:
                return false;
        }
        pos = end;
    }
    if (rank != nullptr) {
        *rank = counts;
    }
    return true;
}

} // namespace

bool filter_match(kbl_str filter, const kbl_str *fields, u32 count) {
    return filter_walk(filter, fields, count, nullptr);
}

bool filter_rank(kbl_str filter, const kbl_str *fields, u32 count, kbl_filter_rank *out) {
    kbl_filter_rank rank{};
    if (!filter_walk(filter, fields, count, &rank)) {
        return false;
    }
    if (out != nullptr) {
        *out = rank;
    }
    return true;
}
