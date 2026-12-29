#pragma once

#include <span>
#include <string>
#include <vector>

struct jmdict_languages final {
    std::vector<std::string> jmdict;   // ISO 639-2/B codes as in xml:lang
    std::vector<std::string> kanjidic; // ISO 639-1 codes as in m_lang
};

jmdict_languages jmdict_resolve_languages(std::span<const std::string> tags);
