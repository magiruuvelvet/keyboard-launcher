#include "core/fold.h"
#include "core/str.h"
#include "core/types.h"
#include "plugins/jmdict/jmdict_deinflect.h"
#include "plugins/jmdict/jmdict_text.h"
#include "plugins/jmdict/jmdict_xml.h"

#include <expat.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

enum element {
    ELEMENT_OTHER,
    ELEMENT_ENT_SEQ,
    ELEMENT_KEB,
    ELEMENT_REB,
    ELEMENT_KE_INF,
    ELEMENT_RE_INF,
    ELEMENT_KE_PRI,
    ELEMENT_RE_PRI,
    ELEMENT_POS,
    ELEMENT_FIELD,
    ELEMENT_MISC,
    ELEMENT_DIAL,
    ELEMENT_NAME_TYPE,
    ELEMENT_GLOSS,
};

element element_of(std::string_view name) {
    struct entry final {
        std::string_view name;
        element kind;
    };

    static constexpr entry ELEMENTS[] = {
        {"ent_seq", ELEMENT_ENT_SEQ},
        {"keb", ELEMENT_KEB},
        {"reb", ELEMENT_REB},
        {"ke_inf", ELEMENT_KE_INF},
        {"re_inf", ELEMENT_RE_INF},
        {"ke_pri", ELEMENT_KE_PRI},
        {"re_pri", ELEMENT_RE_PRI},
        {"pos", ELEMENT_POS},
        {"field", ELEMENT_FIELD},
        {"misc", ELEMENT_MISC},
        {"dial", ELEMENT_DIAL},
        {"name_type", ELEMENT_NAME_TYPE},
        {"gloss", ELEMENT_GLOSS},
        {"trans_det", ELEMENT_GLOSS},
    };

    for (const entry &e : ELEMENTS) {
        if (e.name == name) {
            return e.kind;
        }
    }

    return ELEMENT_OTHER;
}

struct pending_key final {
    std::string text;
    bool reading = false;
    bool search_only = false;
};

struct pending_sense final {
    std::string language; // of the first gloss
    std::vector<std::string> glosses;
    std::vector<u32> codes;
};

struct pending_entry final {
    u32 sequence = 0;
    bool common = false;
    u32 band = JMDICT_NONE;
    u32 classes = 0;
    std::vector<pending_key> keys;
    std::vector<pending_sense> senses;
    std::vector<u32> codes; // entity ids, in order of first use
};

struct words_parse final {
    XML_Parser parser = nullptr;
    std::string_view root;
    std::span<const std::string> languages;
    std::vector<bool> language_seen;
    jmdict_words *out = nullptr;
    std::string error;

    std::vector<std::string> entity_names;
    std::vector<std::string> entity_descriptions;
    std::unordered_map<std::string, u32> entity_ids;

    u32 depth = 0;
    pending_entry entry;
    element leaf = ELEMENT_OTHER;
    u32 leaf_depth = 0;
    std::string text;
    std::string gloss_language;

    std::string folded;
};

void stop_with(words_parse *p, std::string error) {
    if (p->error.empty()) {
        p->error = std::move(error);
    }
    XML_StopParser(p->parser, XML_FALSE);
}

u32 entity_id(words_parse *p, std::string_view name) {
    const auto found = p->entity_ids.find(std::string{name});
    if (found != p->entity_ids.end()) {
        return found->second;
    }

    const u32 id = static_cast<u32>(p->entity_names.size());
    p->entity_names.emplace_back(name);
    p->entity_descriptions.emplace_back();
    p->entity_ids.emplace(std::string{name}, id);
    return id;
}

void on_entity_decl(
    void *data, const XML_Char *name, int parameter, const XML_Char *value, int value_length, const XML_Char *,
    const XML_Char *, const XML_Char *, const XML_Char *) {
    words_parse *p = static_cast<words_parse *>(data);

    if (parameter != 0 || value == nullptr) {
        return;
    }

    const u32 id = entity_id(p, name);
    p->entity_descriptions[id].assign(value, static_cast<std::size_t>(value_length));
}

bool common_priority(std::string_view priority) {
    return priority == "ichi1" ||
           priority == "news1" ||
           priority == "spec1" ||
           priority == "spec2" ||
           priority == "gai1";
}

// nfXX, 0 for anything else
u32 frequency_band(std::string_view priority) {
    if (priority.size() != 4 ||
        !priority.starts_with("nf") ||
        !str_ascii_digit(priority[2]) ||
        !str_ascii_digit(priority[3])) {
        return 0;
    }

    return static_cast<u32>((priority[2] - '0') * 10 + (priority[3] - '0'));
}

void on_priority(pending_entry *entry, std::string_view priority) {
    if (common_priority(priority)) {
        entry->common = true;
    }

    const u32 band = frequency_band(priority);
    if (band != 0 && (entry->band == JMDICT_NONE || band < entry->band)) {
        entry->band = band;
    }
}

void add_code(std::vector<u32> *codes, u32 id) {
    if (std::find(codes->begin(), codes->end(), id) == codes->end()) {
        codes->push_back(id);
    }
}

void on_code(words_parse *p, element kind, std::string_view name) {
    pending_entry &e = p->entry;
    if (kind == ELEMENT_KE_INF || kind == ELEMENT_RE_INF) {
        if (!e.keys.empty() && (name == "sK" || name == "sk")) {
            e.keys.back().search_only = true;
        }
        return;
    }

    const u32 id = entity_id(p, name);
    add_code(&e.codes, id);

    if (kind == ELEMENT_POS) {
        e.classes |= jmdict_class_of(name);
    } else if (!e.senses.empty()) {
        add_code(&e.senses.back().codes, id);
    }
}

// internal entity references in content appear here unexpanded, as "&name;"
void on_default(void *data, const XML_Char *s, int len) {
    words_parse *p = static_cast<words_parse *>(data);
    const element kind = p->leaf;

    if (kind != ELEMENT_KE_INF &&
        kind != ELEMENT_RE_INF &&
        kind != ELEMENT_POS &&
        kind != ELEMENT_FIELD &&
        kind != ELEMENT_MISC &&
        kind != ELEMENT_DIAL &&
        kind != ELEMENT_NAME_TYPE) {
        return;
    }

    const std::string_view ref{s, static_cast<std::size_t>(len)};
    if (ref.size() > 2 && ref.front() == '&' && ref.back() == ';') {
        on_code(p, kind, ref.substr(1, ref.size() - 2));
    }
}

void on_text(void *data, const XML_Char *s, int len) {
    words_parse *p = static_cast<words_parse *>(data);

    if (p->leaf != ELEMENT_OTHER) {
        p->text.append(s, static_cast<std::size_t>(len));
    }
}

std::string_view attribute(const XML_Char **attributes, std::string_view name) {
    for (u32 i = 0; attributes[i] != nullptr; i += 2) {
        if (name == attributes[i]) {
            return attributes[i + 1];
        }
    }

    return {};
}

void on_start(void *data, const XML_Char *name, const XML_Char **attributes) {
    words_parse *p = static_cast<words_parse *>(data);
    ++p->depth;
    const std::string_view tag = name;

    if (p->depth == 1) {
        if (tag != p->root) {
            stop_with(p, "root element: not " + std::string{p->root} + ": " + std::string{tag});
        }
        return;
    }
    if (p->leaf != ELEMENT_OTHER) {
        // a gloss's pri children add their text to the gloss
        return;
    }
    if (tag == "entry") {
        p->entry = pending_entry{};
        return;
    }
    if (tag == "k_ele" || tag == "r_ele") {
        p->entry.keys.push_back(pending_key{{}, tag == "r_ele", false});
        return;
    }
    if (tag == "sense" || tag == "trans") {
        p->entry.senses.emplace_back();
        return;
    }

    const element kind = element_of(tag);

    if (kind == ELEMENT_OTHER) {
        return;
    }

    p->leaf = kind;
    p->leaf_depth = p->depth;
    p->text.clear();

    if (kind == ELEMENT_GLOSS) {
        const std::string_view language = attribute(attributes, "xml:lang");
        p->gloss_language = language.empty() ? "eng" : std::string{language};
    }
}

void add_entry(words_parse *p);

void on_end(void *data, const XML_Char *name) {
    words_parse *p = static_cast<words_parse *>(data);
    const std::string_view tag = name;
    const u32 depth = p->depth--;
    if (p->leaf != ELEMENT_OTHER) {
        if (depth != p->leaf_depth) {
            return;
        }
        const element kind = p->leaf;
        p->leaf = ELEMENT_OTHER;
        pending_entry &e = p->entry;
        switch (kind) {
            case ELEMENT_ENT_SEQ: {
                u64 value = 0;
                for (const char c : p->text) {
                    if (str_ascii_digit(c) && value < 0xffffffffu) {
                        value = value * 10 + static_cast<u64>(c - '0');
                    }
                }
                e.sequence = static_cast<u32>(std::min<u64>(value, 0xffffffffu));
                break;
            }
            case ELEMENT_KEB:
            case ELEMENT_REB:
                if (!e.keys.empty()) {
                    e.keys.back().text = p->text;
                }
                break;
            case ELEMENT_KE_PRI:
            case ELEMENT_RE_PRI:
                on_priority(&e, p->text);
                break;
            case ELEMENT_GLOSS:
                if (!e.senses.empty() && !p->text.empty()) {
                    pending_sense &sense = e.senses.back();
                    if (sense.glosses.empty()) {
                        sense.language = p->gloss_language;
                    }
                    if (sense.language == p->gloss_language) {
                        sense.glosses.push_back(p->text);
                    }
                }
                break;
            case ELEMENT_KE_INF:
            case ELEMENT_RE_INF:
            case ELEMENT_POS:
            case ELEMENT_FIELD:
            case ELEMENT_MISC:
            case ELEMENT_DIAL:
            case ELEMENT_NAME_TYPE:
            case ELEMENT_OTHER:
            default:
                break;
        }
        return;
    }
    if (tag == "entry") {
        add_entry(p);
    }
}

jmdict_span add_text(std::vector<char> *pool, std::string_view text, jmdict_span same_as, std::string_view same_text) {
    return text == same_text ? same_as : jmdict_pool_add(pool, text);
}

void add_entry(words_parse *p) {
    const pending_entry &e = p->entry;
    jmdict_words &w = *p->out;
    const u32 entry_id = static_cast<u32>(w.entries.size());

    jmdict_entry entry;
    entry.sequence = e.sequence;
    entry.flags = e.common ? JMDICT_ENTRY_COMMON : 0;
    entry.band = e.band;
    entry.classes = e.classes;
    w.common_entries += e.common ? 1 : 0;

    // spellings come first in the document, readings after them
    entry.key_first = static_cast<u32>(w.keys.size());
    for (const pending_key &k : e.keys) {
        if (k.text.empty()) {
            continue;
        }
        jmdict_key key;
        key.text = jmdict_pool_add(&w.pool, k.text);
        key.match = add_text(&w.pool, jmdict_hiragana(k.text), key.text, k.text);
        key.entry = entry_id;
        key.flags = (k.reading ? JMDICT_KEY_READING : 0) | (k.search_only ? JMDICT_KEY_SEARCH_ONLY : 0);
        w.keys.push_back(key);
    }
    entry.key_count = static_cast<u32>(w.keys.size()) - entry.key_first;

    std::size_t shown = p->languages.size();
    for (const pending_sense &sense : e.senses) {
        for (std::size_t i = 0; i < p->languages.size(); ++i) {
            if (!sense.glosses.empty() && sense.language == p->languages[i]) {
                p->language_seen[i] = true;
                shown = std::min(shown, i);
            }
        }
    }
    entry.sense_first = static_cast<u32>(w.senses.size());
    if (shown < p->languages.size()) {
        for (const pending_sense &sense : e.senses) {
            if (sense.glosses.empty() || sense.language != p->languages[shown]) {
                continue;
            }
            jmdict_sense out;
            out.gloss_first = static_cast<u32>(w.glosses.size());
            for (const std::string &text : sense.glosses) {
                jmdict_gloss gloss;
                gloss.text = jmdict_pool_add(&w.pool, text);
                fold_text(text, &p->folded);
                gloss.folded = add_text(&w.pool, p->folded, gloss.text, text);
                const std::string whole = jmdict_whole_form(p->folded);
                gloss.whole = add_text(&w.pool, whole, gloss.folded, p->folded);
                w.glosses.push_back(gloss);
            }
            out.gloss_count = static_cast<u32>(w.glosses.size()) - out.gloss_first;
            out.code_first = static_cast<u32>(w.sense_codes.size());
            out.code_count = static_cast<u32>(sense.codes.size());
            w.sense_codes.insert(w.sense_codes.end(), sense.codes.begin(), sense.codes.end());
            w.senses.push_back(out);
        }
    }
    entry.sense_count = static_cast<u32>(w.senses.size()) - entry.sense_first;

    entry.code_first = static_cast<u32>(w.entry_codes.size());
    w.entry_codes.insert(w.entry_codes.end(), e.codes.begin(), e.codes.end());
    entry.code_count = static_cast<u32>(e.codes.size());
    w.entries.push_back(entry);
}

void finish_codes(words_parse *p) {
    jmdict_words &w = *p->out;
    std::vector<u32> counts(p->entity_names.size(), 0);
    for (const u32 id : w.entry_codes) {
        ++counts[id];
    }

    std::vector<u32> used;
    for (u32 id = 0; id < counts.size(); ++id) {
        if (counts[id] > 0) {
            used.push_back(id);
        }
    }

    std::sort(used.begin(), used.end(), [p, &counts](u32 a, u32 b) {
        if (counts[a] != counts[b]) {
            return counts[a] > counts[b];
        }
        return p->entity_names[a] < p->entity_names[b];
    });

    std::vector<u32> renumbered(counts.size(), 0);
    for (u32 i = 0; i < used.size(); ++i) {
        const u32 id = used[i];
        renumbered[id] = i;
        jmdict_code code;
        code.name = jmdict_pool_add(&w.pool, p->entity_names[id]);
        code.description = jmdict_pool_add(&w.pool, p->entity_descriptions[id]);
        code.entries = counts[id];
        w.codes.push_back(code);
    }

    for (std::vector<u32> *ids : {&w.entry_codes, &w.sense_codes}) {
        for (u32 &id : *ids) {
            id = renumbered[id];
        }
    }
}

void finish_key_order(jmdict_words *w) {
    w->key_order.resize(w->keys.size());
    for (u32 i = 0; i < w->key_order.size(); ++i) {
        w->key_order[i] = i;
    }

    std::stable_sort(w->key_order.begin(), w->key_order.end(), [w](u32 a, u32 b) {
        return jmdict_text(w->pool, w->keys[a].match) < jmdict_text(w->pool, w->keys[b].match);
    });
}

} // namespace

bool jmdict_parse_words(
    int fd, const std::atomic<bool> &stop, std::string_view root, std::span<const std::string> languages,
    jmdict_words *words, std::vector<std::string> *missing, jmdict_failure *failure) {
    const XML_Parser parser = XML_ParserCreate("UTF-8");

    if (parser == nullptr) {
        failure->problem = jmdict_problem::unreadable;
        failure->cause = "out of memory";
        return false;
    }

    const auto parser_guard = scope_guard{[parser] {
        XML_ParserFree(parser);
    }};

    words_parse p;
    p.parser = parser;
    p.root = root;
    p.languages = languages;
    p.language_seen.assign(languages.size(), false);
    p.out = words;
    XML_SetUserData(parser, &p);
    XML_SetElementHandler(parser, on_start, on_end);
    XML_SetCharacterDataHandler(parser, on_text);
    XML_SetEntityDeclHandler(parser, on_entity_decl);
    // turns off the expansion of internal entities, which leaves the code names readable
    XML_SetDefaultHandler(parser, on_default);

    if (!jmdict_source_parse(fd, stop, parser, failure)) {
        if (!p.error.empty()) {
            failure->problem = jmdict_problem::malformed;
            failure->cause = p.error;
        }
        return false;
    }

    if (p.depth != 0 || words->entries.empty()) {
        failure->problem = jmdict_problem::malformed;
        failure->cause = "no entries";
        return false;
    }

    finish_codes(&p);
    finish_key_order(words);
    missing->clear();

    for (std::size_t i = 0; i < languages.size(); ++i) {
        if (!p.language_seen[i]) {
            missing->push_back(languages[i]);
        }
    }

    return true;
}
