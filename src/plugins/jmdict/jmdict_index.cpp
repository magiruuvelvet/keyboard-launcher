#include "plugins/jmdict/jmdict_index.h"

#include "core/types.h"
#include "plugins/jmdict/jmdict_gz.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <type_traits>
#include <utility>

namespace {

constexpr char WORDS_MAGIC[8] = {'K', 'B', 'L', 'J', 'M', 'W', 'R', 'D'};
constexpr char KANJI_MAGIC[8] = {'K', 'B', 'L', 'J', 'M', 'K', 'N', 'J'};
constexpr u32 BYTE_ORDER_TAG = 0x01020304;
constexpr std::size_t ALIGNMENT = 8;

// magic, byte order tag, version, source size, mtime seconds and nanoseconds, languages length,
// missing length, payload size, payload CRC-32, reserved
constexpr std::size_t HEADER_SIZE = 8 + 4 + 4 + 8 + 8 + 8 + 4 + 4 + 8 + 4 + 4;

std::string join(const std::vector<std::string> &parts) {
    std::string out;
    for (const std::string &part : parts) {
        if (!out.empty()) {
            out.push_back(',');
        }
        out.append(part);
    }
    return out;
}

std::vector<std::string> split(std::string_view text) {
    std::vector<std::string> parts;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t comma = text.find(',', pos);
        if (comma == std::string_view::npos) {
            comma = text.size();
        }
        parts.emplace_back(text.substr(pos, comma - pos));
        pos = comma + 1;
    }
    return parts;
}

u32 crc_of(std::span<const u8> bytes) {
    u32 crc = 0;
    std::size_t done = 0;
    while (done < bytes.size()) {
        const std::size_t chunk = std::min<std::size_t>(bytes.size() - done, 1u << 30);
        crc = jmdict_crc32(crc, bytes.data() + done, static_cast<u32>(chunk));
        done += chunk;
    }
    return crc;
}

struct writer final {
    std::vector<u8> bytes;

    template<typename T>
    void value(T v) {
        static_assert(std::is_trivially_copyable_v<T>);
        const std::size_t at = this->bytes.size();
        this->bytes.resize(at + sizeof(T));
        std::memcpy(this->bytes.data() + at, &v, sizeof(T));
    }

    void text(std::string_view s) {
        this->bytes.insert(this->bytes.end(), s.begin(), s.end());
    }

    void align() {
        while (this->bytes.size() % ALIGNMENT != 0) {
            this->bytes.push_back(0);
        }
    }

    // T holds only u32 fields or is a plain integer, which keeps sections free of padding bytes
    template<typename T>
    void section(const std::vector<T> &items) {
        static_assert(std::is_trivially_copyable_v<T> && alignof(T) <= ALIGNMENT);
        this->value(static_cast<u64>(items.size()));
        const std::size_t at = this->bytes.size();
        this->bytes.resize(at + items.size() * sizeof(T));
        if (!items.empty()) {
            std::memcpy(this->bytes.data() + at, items.data(), items.size() * sizeof(T));
        }
        this->align();
    }
};

struct reader final {
    std::span<const u8> bytes;
    std::size_t pos = 0;
    bool ok = true;

    template<typename T>
    T value() {
        T v{};
        if (!this->ok || this->bytes.size() - this->pos < sizeof(T)) {
            this->ok = false;
            return v;
        }
        std::memcpy(&v, this->bytes.data() + this->pos, sizeof(T));
        this->pos += sizeof(T);
        return v;
    }

    std::string_view text(std::size_t length) {
        if (!this->ok || this->bytes.size() - this->pos < length) {
            this->ok = false;
            return {};
        }
        // the file bytes hold UTF-8 text here, and char may alias any object representation
        const std::string_view out{reinterpret_cast<const char *>(this->bytes.data() + this->pos), length};
        this->pos += length;
        return out;
    }

    void align() {
        const std::size_t aligned = (this->pos + ALIGNMENT - 1) / ALIGNMENT * ALIGNMENT;
        if (aligned > this->bytes.size()) {
            this->ok = false;
            return;
        }
        this->pos = aligned;
    }

    template<typename T>
    void section(std::vector<T> *items) {
        const u64 count = this->value<u64>();
        if (!this->ok || count > (this->bytes.size() - this->pos) / sizeof(T)) {
            this->ok = false;
            return;
        }
        items->resize(static_cast<std::size_t>(count));
        if (count != 0) {
            std::memcpy(items->data(), this->bytes.data() + this->pos, static_cast<std::size_t>(count) * sizeof(T));
        }
        this->pos += static_cast<std::size_t>(count) * sizeof(T);
        this->align();
    }
};

std::vector<u8> with_header(const char (&magic)[8], const jmdict_index_meta &meta, const writer &payload) {
    const std::string languages = join(meta.languages);
    const std::string missing = join(meta.missing);
    writer out;
    out.text(std::string_view{magic, sizeof(magic)});
    out.value(BYTE_ORDER_TAG);
    out.value(JMDICT_INDEX_VERSION);
    out.value(meta.source.size);
    out.value(meta.source.mtime_sec);
    out.value(meta.source.mtime_nsec);
    out.value(static_cast<u32>(languages.size()));
    out.value(static_cast<u32>(missing.size()));
    out.value(static_cast<u64>(payload.bytes.size()));
    out.value(crc_of(payload.bytes));
    out.value(u32{0});
    out.text(languages);
    out.text(missing);
    out.align();
    out.bytes.insert(out.bytes.end(), payload.bytes.begin(), payload.bytes.end());
    return std::move(out.bytes);
}

// checks the header and leaves r at the payload
bool read_header(
    reader *r, const char (&magic)[8], const jmdict_index_meta &expected, std::vector<std::string> *missing,
    std::string *reason) {
    if (r->bytes.size() < HEADER_SIZE || std::memcmp(r->bytes.data(), magic, sizeof(magic)) != 0) {
        *reason = "invalid header";
        return false;
    }
    r->pos = sizeof(magic);
    if (r->value<u32>() != BYTE_ORDER_TAG) {
        *reason = "byte order mismatch";
        return false;
    }
    if (r->value<u32>() != JMDICT_INDEX_VERSION) {
        *reason = "format version mismatch";
        return false;
    }
    const u64 size = r->value<u64>();
    const s64 mtime_sec = r->value<s64>();
    const s64 mtime_nsec = r->value<s64>();
    if (size != expected.source.size ||
        mtime_sec != expected.source.mtime_sec ||
        mtime_nsec != expected.source.mtime_nsec) {
        *reason = "source changed";
        return false;
    }
    const u32 languages_length = r->value<u32>();
    const u32 missing_length = r->value<u32>();
    const u64 payload_size = r->value<u64>();
    const u32 crc = r->value<u32>();
    r->value<u32>();
    const std::string_view languages = r->text(languages_length);
    const std::string_view missing_text = r->text(missing_length);
    r->align();
    if (!r->ok) {
        *reason = "truncated header";
        return false;
    }
    if (languages != join(expected.languages)) {
        *reason = "language mismatch";
        return false;
    }
    if (payload_size != r->bytes.size() - r->pos) {
        *reason = "truncated payload";
        return false;
    }
    if (crc_of(r->bytes.subspan(r->pos)) != crc) {
        *reason = "checksum mismatch";
        return false;
    }
    *missing = split(missing_text);
    return true;
}

bool range_ok(u64 first, u64 count, std::size_t size) {
    return first <= size && count <= size - first;
}

bool span_ok(jmdict_span span, const std::vector<char> &pool) {
    return range_ok(span.offset, span.length, pool.size());
}

bool gloss_ok(const jmdict_gloss &gloss, const std::vector<char> &pool) {
    return span_ok(gloss.text, pool) && span_ok(gloss.folded, pool) && span_ok(gloss.whole, pool);
}

bool words_ok(const jmdict_words &w, std::string *reason) {
    for (const jmdict_entry &entry : w.entries) {
        if (!range_ok(entry.key_first, entry.key_count, w.keys.size()) ||
            !range_ok(entry.sense_first, entry.sense_count, w.senses.size()) ||
            !range_ok(entry.code_first, entry.code_count, w.entry_codes.size())) {
            *reason = "entry range out of bounds";
            return false;
        }
    }
    for (const jmdict_key &key : w.keys) {
        if (!span_ok(key.text, w.pool) || !span_ok(key.match, w.pool) || key.entry >= w.entries.size()) {
            *reason = "key out of bounds";
            return false;
        }
    }
    for (const jmdict_sense &sense : w.senses) {
        if (!range_ok(sense.gloss_first, sense.gloss_count, w.glosses.size()) ||
            !range_ok(sense.code_first, sense.code_count, w.sense_codes.size())) {
            *reason = "sense range out of bounds";
            return false;
        }
    }
    for (const jmdict_gloss &gloss : w.glosses) {
        if (!gloss_ok(gloss, w.pool)) {
            *reason = "gloss out of bounds";
            return false;
        }
    }
    for (const std::vector<u32> *ids : {&w.entry_codes, &w.sense_codes}) {
        for (const u32 code : *ids) {
            if (code >= w.codes.size()) {
                *reason = "code id out of bounds";
                return false;
            }
        }
    }
    for (const jmdict_code &code : w.codes) {
        if (!span_ok(code.name, w.pool) || !span_ok(code.description, w.pool)) {
            *reason = "code out of bounds";
            return false;
        }
    }
    if (w.key_order.size() != w.keys.size()) {
        *reason = "key order incomplete";
        return false;
    }
    for (const u32 key : w.key_order) {
        if (key >= w.keys.size()) {
            *reason = "key order out of bounds";
            return false;
        }
    }
    return true;
}

bool kanjidic_ok(const jmdict_kanjidic &k, std::string *reason) {
    for (const jmdict_kanji &kanji : k.kanji) {
        if (!span_ok(kanji.literal, k.pool) ||
            !range_ok(kanji.on_first, kanji.on_count, k.readings.size()) ||
            !range_ok(kanji.kun_first, kanji.kun_count, k.readings.size()) ||
            !range_ok(kanji.nanori_first, kanji.nanori_count, k.readings.size()) ||
            !range_ok(kanji.meaning_first, kanji.meaning_count, k.meanings.size())) {
            *reason = "kanji out of bounds";
            return false;
        }
    }
    for (const jmdict_reading &reading : k.readings) {
        if (!span_ok(reading.text, k.pool) || !span_ok(reading.match, k.pool)) {
            *reason = "reading out of bounds";
            return false;
        }
    }
    for (const jmdict_gloss &meaning : k.meanings) {
        if (!gloss_ok(meaning, k.pool)) {
            *reason = "meaning out of bounds";
            return false;
        }
    }
    return true;
}

} // namespace

jmdict_span jmdict_pool_add(std::vector<char> *pool, std::string_view text) {
    const jmdict_span span{static_cast<u32>(pool->size()), static_cast<u32>(text.size())};
    pool->insert(pool->end(), text.begin(), text.end());
    return span;
}

void jmdict_words_prepare(jmdict_words *words) {
    const auto fill = [words](jmdict_corpus *corpus, const std::vector<jmdict_span> &spans) {
        corpus->text.clear();
        corpus->starts.clear();
        for (const jmdict_span span : spans) {
            corpus->starts.push_back(static_cast<u32>(corpus->text.size()));
            corpus->text.append(jmdict_text(words->pool, span));
            corpus->text.push_back('\n');
        }
    };
    std::vector<jmdict_span> spans;
    for (const jmdict_key &key : words->keys) {
        spans.push_back(key.match);
    }
    fill(&words->key_corpus, spans);
    spans.clear();
    for (const jmdict_gloss &gloss : words->glosses) {
        spans.push_back(gloss.folded);
    }
    fill(&words->gloss_corpus, spans);
}

std::vector<u8> jmdict_words_serialize(const jmdict_index_meta &meta, const jmdict_words &words) {
    writer payload;
    payload.value(words.common_entries);
    payload.value(u32{0});
    payload.section(words.entries);
    payload.section(words.keys);
    payload.section(words.senses);
    payload.section(words.glosses);
    payload.section(words.entry_codes);
    payload.section(words.sense_codes);
    payload.section(words.codes);
    payload.section(words.key_order);
    payload.section(words.pool);
    return with_header(WORDS_MAGIC, meta, payload);
}

std::vector<u8> jmdict_kanjidic_serialize(const jmdict_index_meta &meta, const jmdict_kanjidic &kanjidic) {
    writer payload;
    payload.section(kanjidic.kanji);
    payload.section(kanjidic.readings);
    payload.section(kanjidic.meanings);
    payload.section(kanjidic.pool);
    return with_header(KANJI_MAGIC, meta, payload);
}

bool jmdict_words_load(
    std::span<const u8> bytes, const jmdict_index_meta &expected, jmdict_words *words,
    std::vector<std::string> *missing, std::string *reason) {
    reader r{bytes};
    if (!read_header(&r, WORDS_MAGIC, expected, missing, reason)) {
        return false;
    }
    words->common_entries = r.value<u32>();
    r.value<u32>();
    r.section(&words->entries);
    r.section(&words->keys);
    r.section(&words->senses);
    r.section(&words->glosses);
    r.section(&words->entry_codes);
    r.section(&words->sense_codes);
    r.section(&words->codes);
    r.section(&words->key_order);
    r.section(&words->pool);
    if (!r.ok || r.pos != bytes.size()) {
        *reason = "malformed sections";
        return false;
    }
    return words_ok(*words, reason);
}

bool jmdict_kanjidic_load(
    std::span<const u8> bytes, const jmdict_index_meta &expected, jmdict_kanjidic *kanjidic,
    std::vector<std::string> *missing, std::string *reason) {
    reader r{bytes};
    if (!read_header(&r, KANJI_MAGIC, expected, missing, reason)) {
        return false;
    }
    r.section(&kanjidic->kanji);
    r.section(&kanjidic->readings);
    r.section(&kanjidic->meanings);
    r.section(&kanjidic->pool);
    if (!r.ok || r.pos != bytes.size()) {
        *reason = "malformed sections";
        return false;
    }
    return kanjidic_ok(*kanjidic, reason);
}
