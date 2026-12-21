#include "core/fold.h"
#include "core/str.h"
#include "core/types.h"
#include "plugins/jmdict/jmdict_text.h"
#include "plugins/jmdict/jmdict_xml.h"

#include <expat.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

enum element {
    ELEMENT_OTHER,
    ELEMENT_LITERAL,
    ELEMENT_STROKE_COUNT,
    ELEMENT_GRADE,
    ELEMENT_JLPT,
    ELEMENT_FREQ,
    ELEMENT_RAD_VALUE,
    ELEMENT_ON,
    ELEMENT_KUN,
    ELEMENT_NANORI,
    ELEMENT_MEANING,
};

struct pending_meaning final {
    std::string language;
    std::string text;
};

struct pending_kanji final {
    std::string literal;
    u32 strokes = 0;
    u32 grade = 0;
    u32 jlpt = 0;
    u32 frequency = 0;
    u32 radical = 0;
    std::vector<std::string> on;
    std::vector<std::string> kun;
    std::vector<std::string> nanori;
    std::vector<pending_meaning> meanings;
};

struct kanji_parse final {
    XML_Parser parser = nullptr;
    std::span<const std::string> languages;
    std::vector<bool> language_seen;
    jmdict_kanjidic *out = nullptr;
    std::string error;

    u32 depth = 0;
    pending_kanji kanji;
    element leaf = ELEMENT_OTHER;
    std::string text;
    std::string meaning_language;

    std::string folded; // scratch
};

std::string_view attribute(const XML_Char **attributes, std::string_view name) {
    for (u32 i = 0; attributes[i] != nullptr; i += 2) {
        if (name == attributes[i]) {
            return attributes[i + 1];
        }
    }
    return {};
}

// a decimal number, 0 for anything else
u32 number(std::string_view text) {
    text = str_trim(text);
    if (text.empty() || text.size() > 9) {
        return 0;
    }
    u32 value = 0;
    for (const char c : text) {
        if (!str_ascii_digit(c)) {
            return 0;
        }
        value = value * 10 + static_cast<u32>(c - '0');
    }
    return value;
}

void on_start(void *data, const XML_Char *name, const XML_Char **attributes) {
    kanji_parse *p = static_cast<kanji_parse *>(data);
    ++p->depth;
    const std::string_view tag = name;

    if (p->depth == 1) {
        if (tag != "kanjidic2") {
            p->error = "the root element is " + std::string{tag} + ", not kanjidic2";
            XML_StopParser(p->parser, XML_FALSE);
        }
        return;
    }

    element kind = ELEMENT_OTHER;

    if (tag == "character") {
        p->kanji = pending_kanji{};
    } else if (tag == "literal") {
        kind = ELEMENT_LITERAL;
    } else if (tag == "stroke_count") {
        kind = ELEMENT_STROKE_COUNT;
    } else if (tag == "grade") {
        kind = ELEMENT_GRADE;
    } else if (tag == "jlpt") {
        kind = ELEMENT_JLPT;
    } else if (tag == "freq") {
        kind = ELEMENT_FREQ;
    } else if (tag == "rad_value" && attribute(attributes, "rad_type") == "classical") {
        kind = ELEMENT_RAD_VALUE;
    } else if (tag == "reading") {
        const std::string_view type = attribute(attributes, "r_type");
        kind = type == "ja_on" ? ELEMENT_ON : type == "ja_kun" ? ELEMENT_KUN : ELEMENT_OTHER;
    } else if (tag == "nanori") {
        kind = ELEMENT_NANORI;
    } else if (tag == "meaning") {
        kind = ELEMENT_MEANING;
        const std::string_view language = attribute(attributes, "m_lang");
        p->meaning_language = language.empty() ? "en" : std::string{language};
    }

    p->leaf = kind;
    p->text.clear();
}

void on_text(void *data, const XML_Char *s, int len) {
    kanji_parse *p = static_cast<kanji_parse *>(data);
    if (p->leaf != ELEMENT_OTHER) {
        p->text.append(s, static_cast<std::size_t>(len));
    }
}

jmdict_span add_text(std::vector<char> *pool, std::string_view text, jmdict_span same_as, std::string_view same_text) {
    return text == same_text ? same_as : jmdict_pool_add(pool, text);
}

void add_readings(jmdict_kanjidic *k, const std::vector<std::string> &readings, u32 *first, u32 *count) {
    *first = static_cast<u32>(k->readings.size());
    for (const std::string &text : readings) {
        jmdict_reading reading;
        reading.text = jmdict_pool_add(&k->pool, text);
        reading.match = add_text(&k->pool, jmdict_reading_match(text), reading.text, text);
        k->readings.push_back(reading);
    }
    *count = static_cast<u32>(k->readings.size()) - *first;
}

void add_kanji(kanji_parse *p) {
    const pending_kanji &pk = p->kanji;
    const char32_t code_point = jmdict_first_code_point(pk.literal);
    if (code_point == 0) {
        return;
    }

    jmdict_kanjidic &k = *p->out;
    jmdict_kanji kanji;
    kanji.code_point = static_cast<u32>(code_point);
    kanji.literal = jmdict_pool_add(&k.pool, pk.literal);
    kanji.strokes = pk.strokes;
    kanji.grade = pk.grade;
    kanji.jlpt = pk.jlpt;
    kanji.frequency = pk.frequency;
    kanji.radical = pk.radical;
    add_readings(&k, pk.on, &kanji.on_first, &kanji.on_count);
    add_readings(&k, pk.kun, &kanji.kun_first, &kanji.kun_count);
    add_readings(&k, pk.nanori, &kanji.nanori_first, &kanji.nanori_count);

    std::size_t shown = p->languages.size();
    for (const pending_meaning &meaning : pk.meanings) {
        for (std::size_t i = 0; i < p->languages.size(); ++i) {
            if (meaning.language == p->languages[i]) {
                p->language_seen[i] = true;
                shown = std::min(shown, i);
            }
        }
    }

    kanji.meaning_first = static_cast<u32>(k.meanings.size());
    if (shown < p->languages.size()) {
        for (const pending_meaning &meaning : pk.meanings) {
            if (meaning.language != p->languages[shown]) {
                continue;
            }
            jmdict_gloss out;
            out.text = jmdict_pool_add(&k.pool, meaning.text);
            fold_text(meaning.text, &p->folded);
            out.folded = add_text(&k.pool, p->folded, out.text, meaning.text);
            out.whole = add_text(&k.pool, jmdict_whole_form(p->folded), out.folded, p->folded);
            k.meanings.push_back(out);
        }
    }

    kanji.meaning_count = static_cast<u32>(k.meanings.size()) - kanji.meaning_first;
    k.kanji.push_back(kanji);
}

void on_end(void *data, const XML_Char *name) {
    kanji_parse *p = static_cast<kanji_parse *>(data);
    --p->depth;
    const element kind = p->leaf;
    p->leaf = ELEMENT_OTHER;
    pending_kanji &k = p->kanji;

    switch (kind) {
        case ELEMENT_LITERAL:
            k.literal = p->text;
            break;
        case ELEMENT_STROKE_COUNT:
            // later counts are common miscounts
            if (k.strokes == 0) {
                k.strokes = number(p->text);
            }
            break;
        case ELEMENT_GRADE:
            k.grade = number(p->text);
            break;
        case ELEMENT_JLPT:
            k.jlpt = number(p->text);
            break;
        case ELEMENT_FREQ:
            k.frequency = number(p->text);
            break;
        case ELEMENT_RAD_VALUE:
            k.radical = number(p->text);
            break;
        case ELEMENT_ON:
            k.on.push_back(p->text);
            break;
        case ELEMENT_KUN:
            k.kun.push_back(p->text);
            break;
        case ELEMENT_NANORI:
            k.nanori.push_back(p->text);
            break;
        case ELEMENT_MEANING:
            if (!p->text.empty()) {
                k.meanings.push_back(pending_meaning{p->meaning_language, p->text});
            }
            break;
        case ELEMENT_OTHER:
        default:
            if (std::string_view{name} == "character") {
                add_kanji(p);
            }
            break;
    }
}

} // namespace

bool jmdict_parse_kanjidic(
    int fd, const std::atomic<bool> &stop, std::span<const std::string> languages, jmdict_kanjidic *kanjidic,
    std::vector<std::string> *missing, jmdict_failure *failure) {
    const XML_Parser parser = XML_ParserCreate("UTF-8");
    if (parser == nullptr) {
        failure->problem = jmdict_problem::unreadable;
        failure->cause = "out of memory";
        return false;
    }
    const auto parser_guard = scope_guard{[parser] {
        XML_ParserFree(parser);
    }};

    kanji_parse p;
    p.parser = parser;
    p.languages = languages;
    p.language_seen.assign(languages.size(), false);
    p.out = kanjidic;
    XML_SetUserData(parser, &p);
    XML_SetElementHandler(parser, on_start, on_end);
    XML_SetCharacterDataHandler(parser, on_text);

    if (!jmdict_source_parse(fd, stop, parser, failure)) {
        if (!p.error.empty()) {
            failure->problem = jmdict_problem::malformed;
            failure->cause = p.error;
        }
        return false;
    }

    if (kanjidic->kanji.empty()) {
        failure->problem = jmdict_problem::malformed;
        failure->cause = "no characters";
        return false;
    }

    std::stable_sort(kanjidic->kanji.begin(), kanjidic->kanji.end(), [](const jmdict_kanji &a, const jmdict_kanji &b) {
        return a.code_point < b.code_point;
    });

    missing->clear();
    for (std::size_t i = 0; i < languages.size(); ++i) {
        if (!p.language_seen[i]) {
            missing->push_back(languages[i]);
        }
    }

    return true;
}
