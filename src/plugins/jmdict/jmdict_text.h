#pragma once

#include <string>
#include <string_view>
#include <vector>

// true when text holds a code point of the Han, Hiragana or Katakana script, Script_Extensions
// included, which counts U+30FC and U+3005
bool jmdict_has_japanese(std::string_view text);

// true when every code point of a non-empty text belongs to Hiragana or Katakana
bool jmdict_kana_only(std::string_view text);

// true when the last code point belongs to Hiragana or Katakana
bool jmdict_ends_in_kana(std::string_view text);

// text with U+30A1 to U+30F6 mapped to their hiragana
std::string jmdict_hiragana(std::string_view text);

// a kanji reading as hiragana without the okurigana '.' and affix '-' markers
std::string jmdict_reading_match(std::string_view reading);

// folded text without parenthesized parts, its White_Space runs collapsed to one space and trimmed
std::string jmdict_whole_form(std::string_view folded);

// the runs of text between White_Space characters
std::vector<std::string_view> jmdict_split_terms(std::string_view text);

// the first code point of text, 0 for an empty or invalid one
char32_t jmdict_first_code_point(std::string_view text);

// the code points of text in order, invalid bytes skipped
std::vector<char32_t> jmdict_code_points(std::string_view text);
