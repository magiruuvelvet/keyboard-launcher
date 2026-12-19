#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"
#include "plugins/kiten/kiten_dict.h"
#include "plugins/kiten/kiten_format.h"

#include <cstddef>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace {

// the Kiten application's icon
constexpr std::string_view DEFAULT_ICON = "kiten";
constexpr u32 MAX_ENTRY_ACTIONS = 4;

struct kiten_state final {
    const kbl_host *host;
    kbl_instance *instance;
    std::string image;
    u32 image_kind = KBL_IMAGE_ICON;
    kiten_dict *dict = nullptr; // loaded by the first query with text, kept for the instance's lifetime
};

bool kiten_create(const kbl_host *host, kbl_instance *instance, void **state) {
    kiten_state *s = new (std::nothrow) kiten_state{};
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

    *state = s;
    return true;
}

void kiten_destroy(void *state) {
    kiten_state *s = static_cast<kiten_state *>(state);
    if (s->dict != nullptr) {
        kiten_dict_close(s->dict);
    }
    delete s;
}

// false after reporting why the dictionary is unavailable. a failed load is retried by the next query
bool ensure_dict(kiten_state *s, u64 generation) {
    if (s->dict != nullptr) {
        return true;
    }

    std::string path;
    kiten_open_status status = kiten_open_status::refused;
    s->dict = kiten_dict_open(&path, &status);
    const kbl_arg args[] = {{str_from("path"), str_from(path)}};

    switch (status) {
        case kiten_open_status::ok:
            s->host->log(s->instance, str_from("dictionary " + path));
            return true;
        case kiten_open_status::no_dictionary:
            str_report(
                s->host, s->instance, generation, "Kiten's dictionary is not installed", {},
                "no kiten/edict in the generic data locations");
            return false;
        case kiten_open_status::no_deinflection:
            str_report(
                s->host, s->instance, generation, "Kiten's verb deinflection data is not installed", {},
                "no readable kiten/vconj in the generic data locations");
            return false;
        case kiten_open_status::refused:
        default:
            str_report(s->host, s->instance, generation, "Cannot load the dictionary {path}", args);
            return false;
    }
}

// the translated texts every item shares
struct item_texts final {
    std::string copy;
    std::string copy_word;
    std::string copy_reading;
    std::string copy_meanings;
};

void push_entries(const kiten_state &s, u64 generation, const std::vector<kiten_entry> &entries) {
    item_texts texts;
    texts.copy = str_translate(s.host, s.instance, "Copy");
    texts.copy_word = str_translate(s.host, s.instance, "Copy word");
    texts.copy_reading = str_translate(s.host, s.instance, "Copy reading");
    texts.copy_meanings = str_translate(s.host, s.instance, "Copy meanings");

    // sized up front, items point into every one of these
    std::vector<std::string> titles(entries.size());
    std::vector<std::string> readings(entries.size());
    std::vector<std::string> meanings(entries.size());
    std::vector<std::string> fulls(entries.size());
    std::vector<kbl_str> payloads(entries.size() * MAX_ENTRY_ACTIONS);
    std::vector<kbl_action> actions(entries.size() * MAX_ENTRY_ACTIONS);
    std::vector<kbl_item> items(entries.size());

    for (std::size_t i = 0; i < entries.size(); ++i) {
        const kiten_entry &entry = entries[i];
        titles[i] = kiten_title(entry);
        readings[i] = kiten_readings_text(entry);
        meanings[i] = kiten_meanings_text(entry);
        fulls[i] = titles[i];
        if (!meanings[i].empty()) {
            fulls[i].append("\n").append(meanings[i]);
        }

        kbl_str *item_payloads = &payloads[i * MAX_ENTRY_ACTIONS];
        kbl_action *item_actions = &actions[i * MAX_ENTRY_ACTIONS];
        u32 count = 0;
        const auto add_copy = [item_payloads, item_actions, &count](const std::string &label, std::string_view text) {
            item_payloads[count] = str_from(text);
            kbl_action &action = item_actions[count];
            action.label = str_from(label);
            action.kind = KBL_ACTION_COPY;
            action.args = &item_payloads[count];
            action.arg_count = 1;
            ++count;
        };

        add_copy(texts.copy, fulls[i]);
        add_copy(texts.copy_word, entry.word);
        if (!readings[i].empty()) {
            add_copy(texts.copy_reading, readings[i]);
        }
        if (!meanings[i].empty()) {
            add_copy(texts.copy_meanings, meanings[i]);
        }

        kbl_item &item = items[i];
        item.key = str_from(entry.key);
        item.title = str_from(titles[i]);
        item.subtitle = str_from(meanings[i]);
        item.image = str_from(s.image);
        item.image_kind = s.image_kind;
        item.actions = item_actions;
        item.action_count = count;
    }

    s.host->push_items(s.instance, generation, items.data(), static_cast<u32>(items.size()));
}

void kiten_query(void *state, u64 generation, const kbl_match *match) {
    kiten_state &s = *static_cast<kiten_state *>(state);
    s.host->set_layout(s.instance, generation, KBL_LAYOUT_LIST);

    const bool captured = match->capture_count > 1 && match->capture_set[1];
    const std::string_view text = captured ? str_trim(str_view(match->captures[1])) : std::string_view{};
    if (text.empty() || !ensure_dict(&s, generation)) {
        return;
    }

    const std::vector<kiten_entry> entries = kiten_dict_search(s.dict, text, s.host->item_cap(s.instance));

    // libkiten offers no way to stop a search early, which leaves only skipping the push
    if (entries.empty() || s.host->is_canceled(s.instance, generation)) {
        return;
    }

    push_entries(s, generation, entries);
}

u32 kiten_invoke(void *, kbl_str, kbl_str) {
    return KBL_INVOKE_HIDE;
}

constexpr kbl_plugin KITEN_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("kiten");
    plugin.name = str_from("Kiten dictionary");
    plugin.description = str_from("Look up Japanese words in Kiten's EDICT dictionary");
    plugin.create = kiten_create;
    plugin.destroy = kiten_destroy;
    plugin.query = kiten_query;
    plugin.invoke = kiten_invoke;
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &KITEN_PLUGIN;
}
