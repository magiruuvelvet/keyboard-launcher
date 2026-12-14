#pragma once

#include <cstddef>
#include <string_view>

// rejects overlong forms, surrogates and code points above U+10FFFF
bool utf8_valid(std::string_view text);

// the byte length of the well-formed sequence starting at pos, 0 for an ill-formed one or pos past
// the end. the rules are those of utf8_valid
std::size_t utf8_sequence_length(std::string_view text, std::size_t pos);
