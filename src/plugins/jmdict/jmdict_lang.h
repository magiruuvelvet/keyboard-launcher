#pragma once

#include <span>
#include <string>
#include <vector>

struct jmdict_languages final {
    std::vector<std::string> jmdict;   // ISO 639-2/B codes as in xml:lang
    std::vector<std::string> kanjidic; // ISO 639-1 codes as in m_lang
};

// maps BCP 47 tags in order of preference by their primary subtag, duplicates dropped and English
// appended unless present. a subtag without a registered code stays as-is, which finds no data.
jmdict_languages jmdict_resolve_languages(std::span<const std::string> tags);
