#include "core/filter.h"

#include "core/str.h"
#include "core/types.h"
#include "core/utf8.h"
#include "plugin_abi.h"

#include <unicode/uchar.h>
#include <unicode/umachine.h>
#include <unicode/utf8.h>

#include <cstddef>
#include <cstring>
#include <string>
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

bool ascii_only(std::string_view text) {
    for (const char c : text) {
        if (static_cast<u8>(c) >= 0x80) {
            return false;
        }
    }
    return true;
}

// length is the nonzero utf8_sequence_length at pos
UChar32 decode_at(std::string_view text, std::size_t pos, std::size_t length) {
    constexpr u8 LEAD_BITS[] = {0, 0x7f, 0x1f, 0x0f, 0x07};
    UChar32 c = static_cast<u8>(text[pos]) & LEAD_BITS[length];
    for (std::size_t k = 1; k < length; ++k) {
        c = (c << 6) | (static_cast<u8>(text[pos + k]) & 0x3f);
    }
    return c;
}

// the byte length of a White_Space character at pos, 0 for any other character or invalid byte
std::size_t white_space_length(std::string_view text, std::size_t pos) {
    if (str_ascii_space(text[pos])) {
        return 1;
    }
    const std::size_t length = utf8_sequence_length(text, pos);
    return length > 1 && u_isUWhiteSpace(decode_at(text, pos, length)) ? length : 0;
}

// simple case folding, the same for every locale. bytes outside valid UTF-8 pass through unfolded
void fold(std::string_view text, std::string *out) {
    out->clear();
    out->reserve(text.size());
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t length = utf8_sequence_length(text, pos);
        if (length <= 1) {
            out->push_back(str_ascii_lower(text[pos]));
            ++pos;
            continue;
        }
        // folding never yields a surrogate
        const UChar32 folded = u_foldCase(decode_at(text, pos, length), U_FOLD_CASE_DEFAULT);
        char buffer[U8_MAX_LENGTH];
        s32 len = 0;
        U8_APPEND_UNSAFE(buffer, len, folded);
        out->append(buffer, static_cast<std::size_t>(len));
        pos += length;
    }
}

constexpr bool ascii_punctuation(char c) {
    return (c >= '!' && c <= '/') || (c >= ':' && c <= '@') || (c >= '[' && c <= '`') || (c >= '{' && c <= '~');
}

// the ASCII punctuation set adds the symbols Unicode files under S, such as '$' and '|'
bool word_boundary(UChar32 c) {
    if (c < 0x80) {
        return str_ascii_space(static_cast<char>(c)) || ascii_punctuation(static_cast<char>(c));
    }
    const u32 category = U_GET_GC_MASK(c);
    return u_isUWhiteSpace(c) || (category & U_GC_P_MASK) != 0;
}

bool boundary_before(std::string_view text, std::size_t pos) {
    if (pos == 0) {
        return true;
    }
    // a lead byte is never a continuation byte, which leaves at most one valid sequence ending here
    for (std::size_t length = 1; length <= 4 && length <= pos; ++length) {
        if (utf8_sequence_length(text, pos - length) == length) {
            return word_boundary(decode_at(text, pos - length, length));
        }
    }
    return false;
}

bool boundary_at(std::string_view text, std::size_t pos) {
    if (pos == text.size()) {
        return true;
    }
    const std::size_t length = utf8_sequence_length(text, pos);
    return length != 0 && word_boundary(decode_at(text, pos, length));
}

// the term's first character is already known to match. text is either pure ASCII or folded, and
// term is either pure ASCII or folded, which leaves only ASCII letters to fold here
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
        const bool starts_word = boundary_before(text, start);
        const bool ends_word = boundary_at(text, start + term.size());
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
    // pure ASCII terms and fields, such as every Unicode character name, skip folding and keep
    // the memchr search on the caller's bytes
    std::string folded_term;
    std::string folded_field;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t space = white_space_length(text, pos);
        if (space != 0) {
            pos += space;
            continue;
        }
        std::size_t end = pos + 1;
        while (end < text.size() && white_space_length(text, end) == 0) {
            ++end;
        }

        std::string_view term = text.substr(pos, end - pos);
        if (!ascii_only(term)) {
            fold(term, &folded_term);
            term = folded_term;
        }
        term_tier best = TIER_ABSENT;
        // a match needs no tier beyond presence
        const term_tier enough = rank != nullptr ? TIER_WHOLE_WORD : TIER_SUBSTRING;
        for (u32 i = 0; i < count && best < enough; ++i) {
            std::string_view field = safe_view(fields[i]);
            if (!ascii_only(field)) {
                fold(field, &folded_field);
                field = folded_field;
            }
            const term_tier tier = best_tier(field, term);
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
