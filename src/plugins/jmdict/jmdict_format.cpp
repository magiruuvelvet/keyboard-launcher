#include "plugins/jmdict/jmdict_format.h"

#include "core/str.h"

namespace {

constexpr std::string_view LIST_SEPARATOR = "\xE3\x80\x81"; // U+3001 IDEOGRAPHIC COMMA

void append_joined(std::string *out, std::string_view part, std::string_view separator) {
    if (part.empty()) {
        return;
    }

    if (!out->empty()) {
        out->append(separator);
    }

    out->append(part);
}

std::string joined_readings(const jmdict_kanjidic &k, u32 first, u32 count, std::string_view separator) {
    std::string out;

    for (u32 i = 0; i < count; ++i) {
        append_joined(&out, jmdict_text(k.pool, k.readings[first + i].text), separator);
    }

    return out;
}

} // namespace

jmdict_word_texts jmdict_format_word(const jmdict_words &w, u32 entry_id, std::string_view labels) {
    const jmdict_entry &entry = w.entries[entry_id];
    jmdict_word_texts out;
    std::string spellings;
    std::string first_reading;

    for (u32 i = 0; i < entry.key_count; ++i) {
        const jmdict_key &key = w.keys[entry.key_first + i];
        if ((key.flags & JMDICT_KEY_SEARCH_ONLY) != 0) {
            continue;
        }

        const std::string_view text = jmdict_text(w.pool, key.text);

        if ((key.flags & JMDICT_KEY_READING) != 0) {
            append_joined(&out.readings, text, LIST_SEPARATOR);
            if (first_reading.empty()) {
                first_reading = text;
            }
        } else {
            append_joined(&spellings, text, LIST_SEPARATOR);
            if (out.word.empty()) {
                out.word = text;
            }
        }
    }

    if (spellings.empty()) {
        out.title = out.readings;
        out.readings.clear();
        out.word = first_reading;
    } else {
        out.title = spellings;

        if (!out.readings.empty()) {
            out.title.append(" \xE3\x80\x90").append(out.readings).append("\xE3\x80\x91"); // 【 】
        }
    }

    for (u32 s = 0; s < entry.sense_count; ++s) {
        const jmdict_sense &sense = w.senses[entry.sense_first + s];
        std::string glosses;

        for (u32 g = 0; g < sense.gloss_count; ++g) {
            append_joined(&glosses, jmdict_text(w.pool, w.glosses[sense.gloss_first + g].text), ", ");
        }

        std::string prefix;

        if (entry.sense_count > 1) {
            prefix = std::to_string(s + 1);
        }

        for (u32 c = 0; c < sense.code_count; ++c) {
            const jmdict_code &code = w.codes[w.sense_codes[sense.code_first + c]];
            append_joined(&prefix, jmdict_text(w.pool, code.name), ",");
        }

        if (!prefix.empty()) {
            glosses = "(" + prefix + ") " + glosses;
        }

        append_joined(&out.senses, glosses, " ");
    }

    out.subtitle = labels;
    append_joined(&out.subtitle, out.senses, STR_SUBTITLE_SEPARATOR);

    return out;
}

jmdict_kanji_texts jmdict_format_kanji(const jmdict_kanjidic &k, u32 index, std::span<const std::string> details) {
    const jmdict_kanji &kanji = k.kanji[index];
    jmdict_kanji_texts out;
    out.literal = jmdict_text(k.pool, kanji.literal);
    out.readings = joined_readings(k, kanji.on_first, kanji.on_count, LIST_SEPARATOR);

    append_joined(
        &out.readings, joined_readings(k, kanji.kun_first, kanji.kun_count, LIST_SEPARATOR), STR_SUBTITLE_SEPARATOR);
    out.title = out.readings.empty() ? out.literal : out.readings;

    for (u32 m = 0; m < kanji.meaning_count; ++m) {
        append_joined(&out.meanings, jmdict_text(k.pool, k.meanings[kanji.meaning_first + m].text), ", ");
    }

    out.subtitle = out.meanings;

    for (const std::string &detail : details) {
        append_joined(&out.subtitle, detail, STR_SUBTITLE_SEPARATOR);
    }

    return out;
}
