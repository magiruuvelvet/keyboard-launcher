#pragma once

#include <cstddef>
#include <string>
#include <string_view>

// the text rules of the filter services, usable without the host

enum fold_tier {
    FOLD_TIER_ABSENT,
    FOLD_TIER_SUBSTRING,
    FOLD_TIER_WORD_PREFIX,
    FOLD_TIER_WHOLE_WORD,
};

// Unicode simple case folding, the same for every locale. bytes outside valid UTF-8 pass through
// unfolded, ASCII letters among them lowered
void fold_text(std::string_view text, std::string *out);

// the byte length of a White_Space character at pos, 0 for any other character or invalid byte
std::size_t fold_white_space_length(std::string_view text, std::size_t pos);

// the tier of an occurrence at [start, start + length) of text, judged as fold_term_tier does
fold_tier fold_occurrence_tier(std::string_view text, std::size_t start, std::size_t length);

// the best tier among the occurrences of term in text. each of text and term is either pure ASCII
// or the output of fold_text. an occurrence starts a word after an edge, a White_Space character,
// a character of general category P or an ASCII punctuation character, and is a whole word when
// one also follows it
fold_tier fold_term_tier(std::string_view text, std::string_view term);
