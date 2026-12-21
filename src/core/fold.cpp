#include "core/fold.h"

#include "core/str.h"
#include "core/types.h"
#include "core/utf8.h"

#include <unicode/uchar.h>
#include <unicode/umachine.h>
#include <unicode/utf8.h>

#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>

namespace {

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

UChar32 decode(std::string_view text, std::size_t pos, std::size_t length) {
    return static_cast<UChar32>(utf8_decode_at(text, pos, length));
}

bool boundary_before(std::string_view text, std::size_t pos) {
    if (pos == 0) {
        return true;
    }

    // a lead byte is never a continuation byte, which leaves at most one valid sequence ending here
    for (std::size_t length = 1; length <= 4 && length <= pos; ++length) {
        if (utf8_sequence_length(text, pos - length) == length) {
            return word_boundary(decode(text, pos - length, length));
        }
    }

    return false;
}

bool boundary_at(std::string_view text, std::size_t pos) {
    if (pos == text.size()) {
        return true;
    }

    const std::size_t length = utf8_sequence_length(text, pos);
    return length != 0 && word_boundary(decode(text, pos, length));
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

} // namespace

std::size_t fold_white_space_length(std::string_view text, std::size_t pos) {
    if (str_ascii_space(text[pos])) {
        return 1;
    }

    const std::size_t length = utf8_sequence_length(text, pos);
    return length > 1 && u_isUWhiteSpace(decode(text, pos, length)) ? length : 0;
}

void fold_text(std::string_view text, std::string *out) {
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
        const UChar32 folded = u_foldCase(decode(text, pos, length), U_FOLD_CASE_DEFAULT);
        char buffer[U8_MAX_LENGTH];
        s32 len = 0;
        U8_APPEND_UNSAFE(buffer, len, folded);
        out->append(buffer, static_cast<std::size_t>(len));
        pos += length;
    }
}

fold_tier fold_occurrence_tier(std::string_view text, std::size_t start, std::size_t length) {
    if (!boundary_before(text, start)) {
        return FOLD_TIER_SUBSTRING;
    }

    return boundary_at(text, start + length) ? FOLD_TIER_WHOLE_WORD : FOLD_TIER_WORD_PREFIX;
}

fold_tier fold_term_tier(std::string_view text, std::string_view term) {
    fold_tier best = FOLD_TIER_ABSENT;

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

        const fold_tier tier = fold_occurrence_tier(text, start, term.size());
        if (tier > best) {
            best = tier;
        }

        if (best == FOLD_TIER_WHOLE_WORD) {
            break;
        }
    }

    return best;
}
