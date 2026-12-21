#include "core/filter.h"

#include "core/fold.h"
#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"

#include <cstddef>
#include <string>
#include <string_view>

namespace {

// plugin strings may carry a null pointer with a length
std::string_view safe_view(kbl_str str) {
    return str.ptr != nullptr ? std::string_view{str.ptr, str.len} : std::string_view{};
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
        const std::size_t space = fold_white_space_length(text, pos);
        if (space != 0) {
            pos += space;
            continue;
        }
        std::size_t end = pos + 1;
        while (end < text.size() && fold_white_space_length(text, end) == 0) {
            ++end;
        }

        std::string_view term = text.substr(pos, end - pos);
        if (!str_ascii_only(term)) {
            fold_text(term, &folded_term);
            term = folded_term;
        }
        fold_tier best = FOLD_TIER_ABSENT;
        // a match needs no tier beyond presence
        const fold_tier enough = rank != nullptr ? FOLD_TIER_WHOLE_WORD : FOLD_TIER_SUBSTRING;
        for (u32 i = 0; i < count && best < enough; ++i) {
            std::string_view field = safe_view(fields[i]);
            if (!str_ascii_only(field)) {
                fold_text(field, &folded_field);
                field = folded_field;
            }
            const fold_tier tier = fold_term_tier(field, term);
            if (tier > best) {
                best = tier;
            }
        }
        switch (best) {
            case FOLD_TIER_WHOLE_WORD:
                ++counts.whole_words;
                break;
            case FOLD_TIER_WORD_PREFIX:
                ++counts.word_prefixes;
                break;
            case FOLD_TIER_SUBSTRING:
                break;
            case FOLD_TIER_ABSENT:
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
