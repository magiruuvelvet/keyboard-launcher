#pragma once

#include <cstddef>
#include <string>
#include <string_view>

// rejects overlong forms, surrogates and code points above U+10FFFF
bool utf8_valid(std::string_view text);

// the byte length of the well-formed sequence starting at pos, 0 for an ill-formed one or pos past
// the end. the rules are those of utf8_valid
std::size_t utf8_sequence_length(std::string_view text, std::size_t pos);

// the code point at pos, where length is the nonzero utf8_sequence_length at pos
char32_t utf8_decode_at(std::string_view text, std::size_t pos, std::size_t length);

// c is a scalar value
void utf8_append(std::string *out, char32_t c);
