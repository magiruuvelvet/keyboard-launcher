#pragma once

#include "core/types.h"
#include "plugins/shared/plugin_file.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

constexpr u32 JMDICT_INDEX_VERSION = 2;
constexpr u32 JMDICT_NONE = 0xffffffff;

struct jmdict_span final {
    u32 offset = 0;
    u32 length = 0;
};

enum : u32 {
    JMDICT_ENTRY_COMMON = 1,
};

enum : u32 {
    JMDICT_KEY_READING = 1,
    JMDICT_KEY_SEARCH_ONLY = 2,
};

struct jmdict_entry final {
    u32 sequence = 0;
    u32 flags = 0;
    u32 band = JMDICT_NONE;
    u32 classes = 0;
    u32 key_first = 0;
    u32 key_count = 0;
    u32 sense_first = 0;
    u32 sense_count = 0;
    u32 code_first = 0;
    u32 code_count = 0;
};

struct jmdict_key final {
    jmdict_span text;
    jmdict_span match;
    u32 entry = 0;
    u32 flags = 0;
};

struct jmdict_sense final {
    u32 gloss_first = 0;
    u32 gloss_count = 0;
    u32 code_first = 0;
    u32 code_count = 0;
};

struct jmdict_gloss final {
    jmdict_span text;
    jmdict_span folded;
    jmdict_span whole;
};

struct jmdict_code final {
    jmdict_span name;
    jmdict_span description;
    u32 entries = 0;
};

struct jmdict_corpus final {
    std::string text;
    std::vector<u32> starts; // the offset of each record
};

struct jmdict_words final {
    std::vector<jmdict_entry> entries;
    std::vector<jmdict_key> keys;
    std::vector<jmdict_sense> senses;
    std::vector<jmdict_gloss> glosses;
    std::vector<u32> entry_codes;
    std::vector<u32> sense_codes;
    std::vector<jmdict_code> codes;
    std::vector<u32> key_order;
    std::vector<char> pool;
    u32 common_entries = 0;

    jmdict_corpus key_corpus;
    jmdict_corpus gloss_corpus;
};

// strokes, grade, jlpt, frequency and radical are 0 when absent
// on, kun and nanori are ranges of readings
// meanings a range of the shown language's meanings
struct jmdict_kanji final {
    u32 code_point = 0;
    jmdict_span literal;
    u32 strokes = 0;
    u32 grade = 0;
    u32 jlpt = 0;
    u32 frequency = 0;
    u32 radical = 0;
    u32 on_first = 0;
    u32 on_count = 0;
    u32 kun_first = 0;
    u32 kun_count = 0;
    u32 nanori_first = 0;
    u32 nanori_count = 0;
    u32 meaning_first = 0;
    u32 meaning_count = 0;
};

// match is the reading in hiragana without the '.' and '-' markers
struct jmdict_reading final {
    jmdict_span text;
    jmdict_span match;
};

// kanji are ordered by code point
struct jmdict_kanjidic final {
    std::vector<jmdict_kanji> kanji;
    std::vector<jmdict_reading> readings;
    std::vector<jmdict_gloss> meanings;
    std::vector<char> pool;
};

struct jmdict_index_meta final {
    plugin_file_id source;
    std::vector<std::string> languages; // resolved, in order
    std::vector<std::string> missing;   // resolved languages without any data in the source
};

inline std::string_view jmdict_text(const std::vector<char> &pool, jmdict_span span) {
    return std::string_view{pool.data() + span.offset, span.length};
}

// appends text to pool and returns its span
jmdict_span jmdict_pool_add(std::vector<char> *pool, std::string_view text);

// fills the derived parts of a built or loaded index
void jmdict_words_prepare(jmdict_words *words);

std::vector<u8> jmdict_words_serialize(const jmdict_index_meta &meta, const jmdict_words &words);
std::vector<u8> jmdict_kanjidic_serialize(const jmdict_index_meta &meta, const jmdict_kanjidic &kanjidic);

// false with the reason when bytes don't contain an intact index for expected's source and languages
bool jmdict_words_load(
    std::span<const u8> bytes, const jmdict_index_meta &expected, jmdict_words *words,
    std::vector<std::string> *missing, std::string *reason);
bool jmdict_kanjidic_load(
    std::span<const u8> bytes, const jmdict_index_meta &expected, jmdict_kanjidic *kanjidic,
    std::vector<std::string> *missing, std::string *reason);
