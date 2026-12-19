#pragma once

#include <string>
#include <vector>

// one EDICT entry in UTF-8
struct kiten_entry final {
    std::string key; // the entry's EDICT line
    std::string word;
    std::vector<std::string> readings;
    std::vector<std::string> meanings;
};

// the non-empty readings joined by U+3001, or empty when the title shows none: without readings, or
// with readings that only repeat the word
std::string kiten_readings_text(const kiten_entry &entry);

// the word, followed by a space and the readings text between U+3010 and U+3011 when there is one
std::string kiten_title(const kiten_entry &entry);

// the meanings joined by "; "
std::string kiten_meanings_text(const kiten_entry &entry);
