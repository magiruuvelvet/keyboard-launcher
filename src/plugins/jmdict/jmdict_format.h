#pragma once

#include "core/types.h"
#include "plugins/jmdict/jmdict_index.h"

#include <span>
#include <string>
#include <string_view>

struct jmdict_word_texts final {
    std::string title;
    std::string subtitle;
    std::string word;     // the first shown spelling, else the first shown reading
    std::string readings; // the readings part of the title, empty without shown spellings
    std::string senses;   // the subtitle without labels
};

// labels is the translated deinflection labels, empty without deinflection
jmdict_word_texts jmdict_format_word(const jmdict_words &words, u32 entry, std::string_view labels);

struct jmdict_kanji_texts final {
    std::string literal;
    std::string title;
    std::string subtitle;
    std::string readings; // the title, empty when it is the literal
    std::string meanings;
};

// details are the translated detail parts in subtitle order, empty ones skipped
jmdict_kanji_texts jmdict_format_kanji(
    const jmdict_kanjidic &kanjidic, u32 index, std::span<const std::string> details);
