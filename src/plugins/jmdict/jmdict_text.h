#pragma once

#include <string>
#include <string_view>
#include <vector>

bool jmdict_has_japanese(std::string_view text);
bool jmdict_kana_only(std::string_view text);
bool jmdict_ends_in_kana(std::string_view text);

std::string jmdict_hiragana(std::string_view text);
std::string jmdict_reading_match(std::string_view reading);
std::string jmdict_whole_form(std::string_view folded);
std::vector<std::string_view> jmdict_split_terms(std::string_view text);
char32_t jmdict_first_code_point(std::string_view text);
std::vector<char32_t> jmdict_code_points(std::string_view text);
