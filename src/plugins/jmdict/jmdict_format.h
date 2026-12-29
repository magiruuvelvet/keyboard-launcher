#pragma once

#include "core/types.h"
#include "plugins/jmdict/jmdict_index.h"

#include <span>
#include <string>
#include <string_view>

struct jmdict_word_texts final {
    std::string title;
    std::string subtitle;
    std::string word;
    std::string readings;
    std::string senses;
};

jmdict_word_texts jmdict_format_word(const jmdict_words &words, u32 entry, std::string_view labels);

struct jmdict_kanji_texts final {
    std::string literal;
    std::string title;
    std::string subtitle;
    std::string readings;
    std::string meanings;
};

jmdict_kanji_texts jmdict_format_kanji(
    const jmdict_kanjidic &kanjidic, u32 index, std::span<const std::string> details);
