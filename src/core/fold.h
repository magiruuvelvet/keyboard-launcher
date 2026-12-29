#pragma once

#include <cstddef>
#include <string>
#include <string_view>

enum fold_tier {
    FOLD_TIER_ABSENT,
    FOLD_TIER_SUBSTRING,
    FOLD_TIER_WORD_PREFIX,
    FOLD_TIER_WHOLE_WORD,
};

void fold_text(std::string_view text, std::string *out);

std::size_t fold_white_space_length(std::string_view text, std::size_t pos);
std::size_t fold_find_term(std::string_view text, std::string_view term, std::size_t from);

fold_tier fold_occurrence_tier(std::string_view text, std::size_t start, std::size_t length);
fold_tier fold_term_tier(std::string_view text, std::string_view term);
