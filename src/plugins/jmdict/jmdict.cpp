#include "core/fold.h"
#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"
#include "plugins/jmdict/jmdict_build.h"
#include "plugins/jmdict/jmdict_deinflect.h"
#include "plugins/jmdict/jmdict_format.h"
#include "plugins/jmdict/jmdict_lang.h"
#include "plugins/jmdict/jmdict_query.h"
#include "plugins/jmdict/jmdict_search.h"
#include "plugins/jmdict/jmdict_text.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view DEFAULT_ICON = "accessories-dictionary";
constexpr std::string_view COMMON_CODE = "P";
constexpr u32 MAX_ITEM_ACTIONS = 4;

struct jmdict_state final {
    const kbl_host *host = nullptr;
    kbl_instance *instance = nullptr;
    std::string image;
    u32 image_kind = KBL_IMAGE_ICON;
    bool has_words = false;
    bool has_kanjidic = false;
    jmdict_build words;
    jmdict_build kanjidic;
};

// the strings an item points into. items are built only after every entry has its final place
struct item_storage final {
    std::string key;
    std::string title;
    std::string subtitle;
    std::string image;
    u32 image_kind = 0;
    std::string completion;
    std::array<std::string, MAX_ITEM_ACTIONS> labels;
    std::array<std::string, MAX_ITEM_ACTIONS> texts;
    u32 action_count = 0;

    void add_copy(const std::string &label, std::string_view text) {
        if (text.empty() || this->action_count == MAX_ITEM_ACTIONS) {
            return;
        }
        this->labels[this->action_count] = label;
        this->texts[this->action_count] = text;
        ++this->action_count;
    }
};

void push_items(const jmdict_state &s, u64 generation, const std::vector<item_storage> &stored) {
    std::vector<kbl_str> payloads(stored.size() * MAX_ITEM_ACTIONS);
    std::vector<kbl_action> actions(stored.size() * MAX_ITEM_ACTIONS);
    std::vector<kbl_item> items(stored.size());
    for (std::size_t i = 0; i < stored.size(); ++i) {
        const item_storage &in = stored[i];
        for (u32 a = 0; a < in.action_count; ++a) {
            const std::size_t at = i * MAX_ITEM_ACTIONS + a;
            payloads[at] = str_from(in.texts[a]);
            kbl_action &action = actions[at];
            action.label = str_from(in.labels[a]);
            action.kind = KBL_ACTION_COPY;
            action.args = &payloads[at];
            action.arg_count = 1;
        }
        kbl_item &item = items[i];
        item.key = str_from(in.key);
        item.title = str_from(in.title);
        item.subtitle = str_from(in.subtitle);
        item.image = str_from(in.image);
        item.image_kind = in.image_kind;
        item.completion = str_from(in.completion);
        item.actions = in.action_count > 0 ? &actions[i * MAX_ITEM_ACTIONS] : nullptr;
        item.action_count = in.action_count;
    }
    if (!items.empty()) {
        s.host->push_items(s.instance, generation, items.data(), static_cast<u32>(items.size()));
    }
}

std::string translate(const jmdict_state &s, std::string_view text, std::span<const kbl_arg> args = {}) {
    return str_translate(s.host, s.instance, text, args);
}

std::string translate_count(const jmdict_state &s, std::string_view singular, std::string_view plural, u64 count) {
    kbl_message message{};
    message.singular = str_from(singular);
    message.plural = str_from(plural);
    message.count = count;
    const std::size_t len = s.host->translate(s.instance, &message, nullptr, 0);
    std::string out(len, '\0');
    if (len > 0) {
        s.host->translate(s.instance, &message, out.data(), len + 1);
    }
    return out;
}

void report_failure(const jmdict_state &s, const jmdict_build &build, u64 generation) {
    const kbl_arg args[] = {{str_from("path"), str_from(build.path)}};
    std::string_view text;
    switch (build.failure.problem) {
        case jmdict_problem::missing:
            text = "{path}: not found";
            break;
        case jmdict_problem::malformed:
            text = "{path}: invalid dictionary file";
            break;
        case jmdict_problem::too_large:
            text = "{path}: decompressed size too large (max 1 GiB)";
            break;
        case jmdict_problem::unreadable:
        case jmdict_problem::stopped:
        case jmdict_problem::none:
        default:
            text = "{path}: read failed";
            break;
    }
    str_diagnostic(s.host, s.instance, generation, text, args);
}

// the sources' indexes for this query. a failed build is reported and started again
struct sources final {
    const jmdict_words *words = nullptr;
    const jmdict_kanjidic *kanjidic = nullptr;
    bool words_loading = false;
    bool loading = false;
};

void check_build(jmdict_state *s, jmdict_build *build, u64 generation, sources *out) {
    switch (build->state.load(std::memory_order_acquire)) {
        case JMDICT_BUILD_READY:
            if (build->kind == JMDICT_SOURCE_WORDS) {
                out->words = build->words.get();
            } else {
                out->kanjidic = build->kanjidic.get();
            }
            break;
        case JMDICT_BUILD_FAILED:
            report_failure(*s, *build, generation);
            jmdict_build_restart(build);
            break;
        case JMDICT_BUILD_RUNNING:
        default:
            out->loading = true;
            out->words_loading = out->words_loading || build->kind == JMDICT_SOURCE_WORDS;
            break;
    }
}

struct help_code final {
    std::string_view name;
    std::string_view description;
    u32 entries = 0;
};

// the codes with the P pseudo-code among them, by entries then name
std::vector<help_code> help_codes(const jmdict_words &w, std::string_view common_description) {
    std::vector<help_code> codes;
    for (const jmdict_code &code : w.codes) {
        codes.push_back(help_code{jmdict_text(w.pool, code.name), jmdict_text(w.pool, code.description), code.entries});
    }
    const help_code common{COMMON_CODE, common_description, w.common_entries};
    const auto at = std::find_if(codes.begin(), codes.end(), [&common](const help_code &c) {
        return c.entries < common.entries || (c.entries == common.entries && c.name > common.name);
    });
    codes.insert(at, common);
    return codes;
}

// the query text a code item completes to, before its group, or nullopt when the capture can't
// be located in the query
std::optional<std::string> completion_base(const kbl_match &match, const jmdict_query &q) {
    const std::string_view full = str_view(match.captures[0]);
    const bool captured = match.capture_count > 1 && match.capture_set[1];
    if (!captured) {
        return std::string{full} + " ";
    }
    const std::string_view capture = str_view(match.captures[1]);
    if (!full.ends_with(capture)) {
        return std::nullopt;
    }
    std::string base{full.substr(0, full.size() - capture.size())};
    base.append(q.open_group ? capture.substr(0, q.open_start) : capture);
    return base;
}

void push_help(
    const jmdict_state &s, u64 generation, const kbl_match &match, const jmdict_query &q, const jmdict_words *w) {
    const u32 cap = s.host->item_cap(s.instance);
    std::vector<item_storage> items;
    if (cap == 0) {
        return;
    }
    item_storage syntax;
    syntax.key = "/help";
    syntax.title = translate(s, "Type a word, reading or meaning to look up");
    if (w != nullptr) {
        syntax.subtitle = translate(s, "Groups such as (n,vs) filter by code, in any order");
    }
    items.push_back(std::move(syntax));

    if (w != nullptr) {
        const std::optional<std::string> base = completion_base(match, q);
        // the codes point into it
        const std::string common_description = translate(s, "common word");
        for (const help_code &code : help_codes(*w, common_description)) {
            if (items.size() >= cap) {
                break;
            }
            const bool shown =
                q.open_group ? code.name.starts_with(q.open_part)
                             : q.codes.empty() || std::find(q.codes.begin(), q.codes.end(), code.name) != q.codes.end();
            if (!shown) {
                continue;
            }
            item_storage item;
            item.key = "/code/" + std::string{code.name};
            item.title = "(" + std::string{code.name} + ")";
            item.subtitle = code.description;
            if (base.has_value()) {
                item.completion = *base + item.title + " ";
            }
            items.push_back(std::move(item));
        }
    }
    push_items(s, generation, items);
}

// false after reporting the first unknown code
bool resolve_codes(
    const jmdict_state &s, u64 generation, const jmdict_query &q, const jmdict_words *w,
    jmdict_search_request *request) {
    bool known_all = true;
    for (const std::string &name : q.codes) {
        if (name == COMMON_CODE) {
            request->common_only = true;
            continue;
        }
        bool known = false;
        for (u32 id = 0; w != nullptr && id < w->codes.size() && !known; ++id) {
            if (jmdict_text(w->pool, w->codes[id].name) == name) {
                request->codes.push_back(id);
                known = true;
            }
        }
        if (!known) {
            const kbl_arg args[] = {{str_from("code"), str_from(name)}};
            str_diagnostic(s.host, s.instance, generation, "unknown code: {code}", args);
            known_all = false;
        }
    }
    return known_all;
}

void append_word_items(
    const jmdict_state &s, const sources &src, const jmdict_search_result &result, std::vector<item_storage> *items) {
    if (!result.words.empty()) {
        const std::string copy = translate(s, "Copy");
        const std::string copy_word = translate(s, "Copy word");
        const std::string copy_reading = translate(s, "Copy reading");
        const std::string copy_meanings = translate(s, "Copy meanings");
        std::array<std::string, JMDICT_LABEL_COUNT> label_texts;
        for (const jmdict_word_hit &hit : result.words) {
            std::string labels;
            for (const u8 label : hit.labels) {
                std::string &text = label_texts[label < JMDICT_LABEL_COUNT ? label : 0];
                if (text.empty()) {
                    text = translate(s, jmdict_label_text(label));
                }
                if (!labels.empty()) {
                    labels.append(", ");
                }
                labels.append(text);
            }
            const jmdict_word_texts texts = jmdict_format_word(*src.words, hit.entry, labels);
            item_storage item;
            item.key = "/word/" + std::to_string(src.words->entries[hit.entry].sequence);
            item.title = texts.title;
            item.subtitle = texts.subtitle;
            item.image = s.image;
            item.image_kind = s.image_kind;
            const std::string full = texts.subtitle.empty() ? texts.title : texts.title + "\n" + texts.subtitle;
            item.add_copy(copy, full);
            item.add_copy(copy_word, texts.word);
            item.add_copy(copy_reading, texts.readings);
            item.add_copy(copy_meanings, texts.senses);
            items->push_back(std::move(item));
        }
    }
}

void append_kanji_items(
    const jmdict_state &s, const sources &src, const jmdict_search_result &result, std::vector<item_storage> *items) {
    if (!result.kanji.empty()) {
        const std::string copy = translate(s, "Copy");
        const std::string copy_kanji = translate(s, "Copy kanji");
        const std::string copy_readings = translate(s, "Copy readings");
        const std::string copy_meanings = translate(s, "Copy meanings");
        for (const u32 index : result.kanji) {
            const jmdict_kanjidic &k = *src.kanjidic;
            const jmdict_kanji &kanji = k.kanji[index];
            std::vector<std::string> details;
            if (kanji.strokes != 0) {
                details.push_back(translate_count(s, "{count} stroke", "{count} strokes", kanji.strokes));
            }
            const auto number_detail = [&s, &details](std::string_view text, std::string_view name, u32 value) {
                if (value != 0) {
                    const std::string number = std::to_string(value);
                    const kbl_arg args[] = {{str_from(name), str_from(number)}};
                    details.push_back(translate(s, text, args));
                }
            };
            number_detail("grade {grade}", "grade", kanji.grade);
            number_detail("JLPT {level}", "level", kanji.jlpt);
            number_detail("radical {radical}", "radical", kanji.radical);
            std::string nanori;
            for (u32 i = 0; i < kanji.nanori_count; ++i) {
                if (!nanori.empty()) {
                    nanori.append("\xE3\x80\x81");
                }
                nanori.append(jmdict_text(k.pool, k.readings[kanji.nanori_first + i].text));
            }
            details.push_back(nanori);

            const jmdict_kanji_texts texts = jmdict_format_kanji(k, index, details);
            item_storage item;
            item.key = "/kanji/" + texts.literal;
            item.title = texts.title;
            item.subtitle = texts.subtitle;
            item.image = texts.literal;
            item.image_kind = KBL_IMAGE_TEXT;
            std::string full = texts.literal + " " + texts.title;
            if (!texts.subtitle.empty()) {
                full.append("\n").append(texts.subtitle);
            }
            item.add_copy(copy, full);
            item.add_copy(copy_kanji, texts.literal);
            item.add_copy(copy_readings, texts.readings);
            item.add_copy(copy_meanings, texts.meanings);
            items->push_back(std::move(item));
        }
    }
}

void push_results(const jmdict_state &s, u64 generation, const sources &src, const jmdict_search_result &result) {
    std::vector<item_storage> items;
    items.reserve(result.words.size() + result.kanji.size());
    if (result.kanji_first) {
        append_kanji_items(s, src, result, &items);
        append_word_items(s, src, result, &items);
    } else {
        append_word_items(s, src, result, &items);
        append_kanji_items(s, src, result, &items);
    }
    push_items(s, generation, items);
}

bool jmdict_create(const kbl_host *host, kbl_instance *instance, void **state) {
    jmdict_state *s = new (std::nothrow) jmdict_state{};
    if (s == nullptr) {
        host->log(instance, str_from("out of memory"));
        return false;
    }
    s->host = host;
    s->instance = instance;

    std::string error;
    if (!str_setting_image(host, instance, "icon", DEFAULT_ICON, &s->image, &s->image_kind, &error)) {
        host->log(instance, str_from(error));
        delete s;
        return false;
    }

    s->words.path = str_setting_path(host, instance, "jmdict");
    s->kanjidic.path = str_setting_path(host, instance, "kanjidic");
    s->has_words = !s->words.path.empty();
    s->has_kanjidic = !s->kanjidic.path.empty();
    if (!s->has_words && !s->has_kanjidic) {
        host->log(instance, str_from("jmdict, kanjidic: missing or invalid path"));
        delete s;
        return false;
    }

    std::vector<std::string> tags;
    u32 count = 0;
    if (host->setting_count(instance, str_from("languages"), &count)) {
        tags = str_setting_list(host, instance, "languages");
    } else {
        kbl_str tag{};
        while (host->language(instance, static_cast<u32>(tags.size()), &tag)) {
            tags.emplace_back(str_view(tag));
        }
    }
    const jmdict_languages languages = jmdict_resolve_languages(tags);
    const std::string_view private_dir = str_view(host->private_dir(instance));

    s->words.kind = JMDICT_SOURCE_WORDS;
    s->words.languages = languages.jmdict;
    s->kanjidic.kind = JMDICT_SOURCE_KANJIDIC;
    s->kanjidic.languages = languages.kanjidic;
    for (jmdict_build *build : {&s->words, &s->kanjidic}) {
        build->host = host;
        build->instance = instance;
        if (!private_dir.empty()) {
            build->cache_path =
                str_path_join(private_dir, build->kind == JMDICT_SOURCE_WORDS ? "jmdict.index" : "kanjidic.index");
        }
    }
    if (s->has_words) {
        jmdict_build_start(&s->words);
    }
    if (s->has_kanjidic) {
        jmdict_build_start(&s->kanjidic);
    }

    *state = s;
    return true;
}

void jmdict_destroy(void *state) {
    jmdict_state *s = static_cast<jmdict_state *>(state);
    jmdict_build_stop(&s->words);
    jmdict_build_stop(&s->kanjidic);
    delete s;
}

void jmdict_query_run(void *state, u64 generation, const kbl_match *match) {
    jmdict_state &s = *static_cast<jmdict_state *>(state);
    s.host->set_layout(s.instance, generation, KBL_LAYOUT_LIST);

    const bool captured = match->capture_count > 1 && match->capture_set[1];
    const std::string_view capture = captured ? str_view(match->captures[1]) : std::string_view{};
    const jmdict_query q = jmdict_parse_query(capture);

    sources src;
    if (s.has_words) {
        check_build(&s, &s.words, generation, &src);
    }
    if (s.has_kanjidic) {
        check_build(&s, &s.kanjidic, generation, &src);
    }

    const std::vector<std::string_view> terms = jmdict_split_terms(q.search);
    if (terms.empty()) {
        if (src.words_loading) {
            return;
        }
        jmdict_search_request ignored;
        if (src.words != nullptr && !resolve_codes(s, generation, q, src.words, &ignored)) {
            return;
        }
        push_help(s, generation, *match, q, src.words);
        return;
    }
    if (src.loading) {
        str_diagnostic(s.host, s.instance, generation, "dictionary: loading");
        return;
    }

    jmdict_search_request request;
    if (!resolve_codes(s, generation, q, src.words, &request)) {
        return;
    }
    request.kanji = q.codes.empty();
    request.cap = s.host->item_cap(s.instance);
    std::string folded;
    for (const std::string_view term : terms) {
        if (jmdict_has_japanese(term)) {
            request.japanese.emplace_back(term);
            request.japanese_hira.push_back(jmdict_hiragana(term));
        } else {
            fold_text(term, &folded);
            request.latin.push_back(folded);
        }
    }

    const jmdict_cancel cancel{s.host, s.instance, generation};
    jmdict_search_result result;
    if (!jmdict_search(src.words, src.kanjidic, request, cancel, &result)) {
        return;
    }
    push_results(s, generation, src, result);
}

u32 jmdict_invoke(void *, kbl_str, kbl_str) {
    return KBL_INVOKE_HIDE;
}

constexpr kbl_plugin JMDICT_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("jmdict");
    plugin.name = str_from("JMdict dictionary");
    plugin.description = str_from("Look up Japanese words in JMdict and kanji in KANJIDIC2");
    plugin.create = jmdict_create;
    plugin.destroy = jmdict_destroy;
    plugin.query = jmdict_query_run;
    plugin.invoke = jmdict_invoke;
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &JMDICT_PLUGIN;
}
