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
constexpr std::string_view NAME_IMAGE = "名";
constexpr u32 MAX_ITEM_ACTIONS = 4;

struct jmdict_state final {
    const kbl_host *host = nullptr;
    kbl_instance *instance = nullptr;
    std::string image;
    u32 image_kind = KBL_IMAGE_ICON;
    bool has_words = false;
    bool has_names = false;
    bool has_kanjidic = false;
    jmdict_build words;
    jmdict_build names;
    jmdict_build kanjidic;
};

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

struct sources final {
    const jmdict_words *words = nullptr;
    const jmdict_words *names = nullptr;
    const jmdict_kanjidic *kanjidic = nullptr;
    bool words_loading = false;
    bool names_loading = false;
    bool kanjidic_loading = false;
};

bool check_build(const jmdict_state &s, jmdict_build *build, u64 generation, bool *loading) {
    switch (build->state.load(std::memory_order_acquire)) {
        case JMDICT_BUILD_READY:
            return true;
        case JMDICT_BUILD_FAILED:
            report_failure(s, *build, generation);
            jmdict_build_restart(build);
            return false;
        case JMDICT_BUILD_RUNNING:
        default:
            *loading = true;
            return false;
    }
}

struct help_code final {
    std::string_view name;
    std::string_view description;
    u32 entries = 0;
    bool in_names = false;
};

std::vector<help_code> help_codes(const sources &src, std::string_view common_description) {
    const u32 common_entries = src.words != nullptr ? src.words->common_entries : 0;
    std::vector<help_code> codes{help_code{COMMON_CODE, common_description, common_entries, false}};

    for (const jmdict_words *w : {src.words, src.names}) {
        if (w == nullptr) {
            continue;
        }

        const bool in_names = w == src.names;

        for (const jmdict_code &code : w->codes) {
            const std::string_view name = jmdict_text(w->pool, code.name);
            const auto known = std::find_if(codes.begin(), codes.end(), [name](const help_code &c) {
                return c.name == name;
            });

            if (known != codes.end()) {
                known->entries += code.entries;
                known->in_names = known->in_names || in_names;
            } else {
                codes.push_back(help_code{name, jmdict_text(w->pool, code.description), code.entries, in_names});
            }
        }
    }

    std::sort(codes.begin(), codes.end(), [](const help_code &a, const help_code &b) {
        if (a.in_names != b.in_names) {
            return b.in_names;
        }

        return a.entries != b.entries ? a.entries > b.entries : a.name < b.name;
    });

    return codes;
}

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
    const jmdict_state &s, u64 generation, const kbl_match &match, const jmdict_query &q, const sources &src) {
    const u32 cap = s.host->item_cap(s.instance);
    const bool has_codes = src.words != nullptr || src.names != nullptr;
    std::vector<item_storage> items;

    if (cap == 0) {
        return;
    }

    item_storage syntax;
    syntax.key = "/help";
    syntax.title = translate(s, "Type a word, reading or meaning to look up");

    if (has_codes) {
        syntax.subtitle = translate(s, "Groups such as (n,vs) filter by code, in any order");
    }

    items.push_back(std::move(syntax));

    if (has_codes) {
        const std::optional<std::string> base = completion_base(match, q);
        const std::string common_description = translate(s, "common word");
        const std::string name_label = translate(s, "JMnedict name");

        for (const help_code &code : help_codes(src, common_description)) {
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

            if (code.in_names) {
                item.title.append(STR_SUBTITLE_SEPARATOR).append(name_label);
                item.image = NAME_IMAGE;
                item.image_kind = KBL_IMAGE_TEXT;
            }

            items.push_back(std::move(item));
        }
    }

    push_items(s, generation, items);
}

bool add_code_id(const jmdict_words *w, std::string_view name, std::vector<u32> *ids) {
    if (w == nullptr) {
        return false;
    }

    for (u32 id = 0; id < w->codes.size(); ++id) {
        if (jmdict_text(w->pool, w->codes[id].name) == name) {
            ids->push_back(id);
            return true;
        }
    }

    return false;
}

bool resolve_codes(
    const jmdict_state &s, u64 generation, const jmdict_query &q, const sources &src, jmdict_search_request *request) {
    bool known_all = true;
    bool all_in_words = true;
    bool all_in_names = true;

    for (const std::string &name : q.codes) {
        if (name == COMMON_CODE) {
            request->common_only = true;
            continue;
        }

        const bool in_words = add_code_id(src.words, name, &request->word_codes);
        const bool in_names = add_code_id(src.names, name, &request->name_codes);
        all_in_words = all_in_words && in_words;
        all_in_names = all_in_names && in_names;

        if (!in_words && !in_names) {
            const kbl_arg args[] = {{str_from("code"), str_from(name)}};
            str_diagnostic(s.host, s.instance, generation, "unknown code: {code}", args);
            known_all = false;
        }
    }

    request->words = all_in_words ? src.words : nullptr;
    request->names = all_in_names && !request->name_codes.empty() ? src.names : nullptr;

    return known_all;
}

void append_word_items(const jmdict_state &s, const jmdict_search_result &result, std::vector<item_storage> *items) {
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

            const jmdict_word_texts texts = jmdict_format_word(*hit.words, hit.entry, labels);

            item_storage item;
            item.key = "/word/" + std::to_string(hit.words->entries[hit.entry].sequence);
            item.title = texts.title;
            item.subtitle = texts.subtitle;

            if (hit.is_name) {
                item.image = NAME_IMAGE;
                item.image_kind = KBL_IMAGE_TEXT;
            } else {
                item.image = s.image;
                item.image_kind = s.image_kind;
            }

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
        append_word_items(s, result, &items);
    } else {
        append_word_items(s, result, &items);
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
    s->names.path = str_setting_path(host, instance, "jmnedict");
    s->kanjidic.path = str_setting_path(host, instance, "kanjidic");
    s->has_words = !s->words.path.empty();
    s->has_names = !s->names.path.empty();
    s->has_kanjidic = !s->kanjidic.path.empty();

    if (!s->has_words && !s->has_names && !s->has_kanjidic) {
        host->log(instance, str_from("jmdict, jmnedict, kanjidic: missing or invalid path"));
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
    s->names.kind = JMDICT_SOURCE_NAMES;
    s->names.languages = languages.jmdict;
    s->kanjidic.kind = JMDICT_SOURCE_KANJIDIC;
    s->kanjidic.languages = languages.kanjidic;

    if (!private_dir.empty()) {
        s->words.cache_path = str_path_join(private_dir, "jmdict.index");
        s->names.cache_path = str_path_join(private_dir, "jmnedict.index");
        s->kanjidic.cache_path = str_path_join(private_dir, "kanjidic.index");
    }

    for (jmdict_build *build : {&s->words, &s->names, &s->kanjidic}) {
        build->host = host;
        build->instance = instance;
    }

    if (s->has_words) {
        jmdict_build_start(&s->words);
    }

    if (s->has_names) {
        jmdict_build_start(&s->names);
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
    jmdict_build_stop(&s->names);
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

    if (s.has_words && check_build(s, &s.words, generation, &src.words_loading)) {
        src.words = s.words.words.get();
    }

    if (s.has_names && check_build(s, &s.names, generation, &src.names_loading)) {
        src.names = s.names.words.get();
    }

    if (s.has_kanjidic && check_build(s, &s.kanjidic, generation, &src.kanjidic_loading)) {
        src.kanjidic = s.kanjidic.kanjidic.get();
    }

    const std::vector<std::string_view> terms = jmdict_split_terms(q.search);

    if (terms.empty()) {
        if (src.words_loading || src.names_loading) {
            return;
        }

        jmdict_search_request ignored;
        const bool has_codes = src.words != nullptr || src.names != nullptr;

        if (has_codes && !resolve_codes(s, generation, q, src, &ignored)) {
            return;
        }

        push_help(s, generation, *match, q, src);
        return;
    }

    if (src.words_loading || src.kanjidic_loading || (src.names_loading && !q.codes.empty())) {
        str_diagnostic(s.host, s.instance, generation, "dictionary: loading");
        return;
    }

    jmdict_search_request request;

    if (!resolve_codes(s, generation, q, src, &request)) {
        return;
    }

    request.kanjidic = q.codes.empty() ? src.kanjidic : nullptr;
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
    if (!jmdict_search(request, cancel, &result)) {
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
    plugin.description = str_from("Look up Japanese words in JMdict, names in JMnedict and Kanji in KANJIDIC2");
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
