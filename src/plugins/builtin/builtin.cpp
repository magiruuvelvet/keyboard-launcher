#include "plugins/builtin/builtin.h"

#include "core/catalog.h"
#include "core/config.h"
#include "core/host.h"
#include "core/i18n.h"
#include "core/instance.h"
#include "core/plugin_abi.h"
#include "core/str.h"
#include "core/types.h"

#include <cstddef>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::string host_text(std::string_view text) {
    return i18n_text(I18N_HOST_DOMAIN, "", text);
}

// one item whose invoke hands request to the host. title, subtitle and label are source texts
struct single_item final {
    std::string_view key;
    std::string_view title;
    std::string_view subtitle; // also the descriptor description
    std::string_view image;    // an icon theme name
    std::string_view label;
    host_request request;
};

constexpr single_item QUIT_ITEM = {
    "quit",
    "Quit keyboard-launcher",
    "Terminate the resident process",
    "application-exit",
    "Quit",
    host_request::quit,
};

constexpr single_item RELOAD_ITEM = {
    "reload",
    "Reload keyboard-launcher",
    "Reload the configuration and every instance",
    "view-refresh",
    "Reload",
    host_request::reload,
};

struct builtin_state final {
    const kbl_host *host;
    kbl_instance *instance;
    const single_item *item; // null for help
};

bool create_state(const kbl_host *host, kbl_instance *instance, const single_item *item, void **state) {
    *state = new (std::nothrow) builtin_state{host, instance, item};
    return *state != nullptr;
}

void builtin_destroy(void *state) {
    delete static_cast<builtin_state *>(state);
}

bool quit_create(const kbl_host *host, kbl_instance *instance, void **state) {
    return create_state(host, instance, &QUIT_ITEM, state);
}

bool reload_create(const kbl_host *host, kbl_instance *instance, void **state) {
    return create_state(host, instance, &RELOAD_ITEM, state);
}

void single_query(void *state, u64 generation, const kbl_match *) {
    const builtin_state *s = static_cast<const builtin_state *>(state);
    const single_item &spec = *s->item;
    const kbl_str args[] = {str_from(spec.key)};
    const std::string label = host_text(spec.label);
    const std::string title = host_text(spec.title);
    const std::string subtitle = host_text(spec.subtitle);

    kbl_action action{};
    action.label = str_from(label);
    action.kind = KBL_ACTION_INVOKE;
    action.args = args;
    action.arg_count = 1;

    kbl_item item{};
    item.key = str_from(spec.key);
    item.title = str_from(title);
    item.subtitle = str_from(subtitle);
    item.image = str_from(spec.image);
    item.image_kind = KBL_IMAGE_ICON;
    item.actions = &action;
    item.action_count = 1;
    s->host->push_items(s->instance, generation, &item, 1);
}

u32 single_invoke(void *state, kbl_str action_id, kbl_str) {
    const builtin_state *s = static_cast<const builtin_state *>(state);
    if (str_view(action_id) == s->item->key) {
        instance_request(s->instance, s->item->request);
    }
    return KBL_INVOKE_HIDE;
}

bool ascii_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

char ascii_lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool contains_folded(std::string_view text, std::string_view term) {
    if (term.size() > text.size()) {
        return false;
    }
    for (std::size_t start = 0; start + term.size() <= text.size(); ++start) {
        std::size_t i = 0;
        while (i < term.size() && ascii_lower(text[start + i]) == ascii_lower(term[i])) {
            ++i;
        }
        if (i == term.size()) {
            return true;
        }
    }
    return false;
}

// the bundled-plugin filter rule: every whitespace-separated term occurs in one of fields,
// folding ASCII letters only
bool filter_match(std::string_view filter, std::span<const std::string_view> fields) {
    std::size_t pos = 0;
    while (pos < filter.size()) {
        if (ascii_space(filter[pos])) {
            ++pos;
            continue;
        }
        std::size_t end = pos;
        while (end < filter.size() && !ascii_space(filter[end])) {
            ++end;
        }

        const std::string_view term = filter.substr(pos, end - pos);
        bool found = false;
        for (const std::string_view field : fields) {
            if (contains_folded(field, term)) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
        pos = end;
    }
    return true;
}

std::string help_triggers(const std::vector<config_trigger> &triggers) {
    std::string out;
    for (const config_trigger &t : triggers) {
        if (!out.empty()) {
            out += ", ";
        }
        switch (t.match) {
            case trigger_match::prefix:
                out += t.pattern;
                break;
            case trigger_match::regex:
                out += '/';
                out += t.pattern;
                out += '/';
                break;
            case trigger_match::any:
            default:
                out += "any";
                break;
        }
    }
    return out;
}

// descriptor texts translate within the plugin's domain. a configured plugin value is data
std::string help_subtitle(const catalog_entry &entry) {
    const std::string triggers = help_triggers(entry.triggers);
    const bool translated = !entry.domain.empty();
    const std::string plugin = translated ? i18n_text(entry.domain, "", entry.plugin) : entry.plugin;
    const std::string description = translated ? i18n_text(entry.domain, "", entry.description) : entry.description;
    const std::string_view parts[] = {
        plugin,
        entry.failure.empty() ? std::string_view{description} : std::string_view{entry.failure},
        triggers,
    };

    std::string out;
    for (const std::string_view part : parts) {
        if (part.empty()) {
            continue;
        }
        if (!out.empty()) {
            out += " · ";
        }
        out += part;
    }
    return out;
}

// the first trigger's completion in declared order: a prefix pattern, or a regex trigger's
// configured completion
std::string_view help_completion(const std::vector<config_trigger> &triggers) {
    for (const config_trigger &t : triggers) {
        if (t.match == trigger_match::prefix) {
            return t.pattern;
        }
        if (t.match == trigger_match::regex && !t.completion.empty()) {
            return t.completion;
        }
    }
    return {};
}

bool help_create(const kbl_host *host, kbl_instance *instance, void **state) {
    if (instance_catalog(instance) == nullptr) {
        host->log(instance, str_from("help needs the host's catalog"));
        return false;
    }
    return create_state(host, instance, nullptr, state);
}

void help_query(void *state, u64 generation, const kbl_match *match) {
    const builtin_state *s = static_cast<const builtin_state *>(state);
    const std::string_view filter = match->capture_count > 1 ? str_view(match->captures[1]) : std::string_view{};
    const std::vector<catalog_entry> entries = instance_catalog(s->instance)->snapshot();

    std::vector<const catalog_entry *> listed;
    for (const catalog_entry &entry : entries) {
        const std::string_view fields[] = {entry.name, entry.title, entry.plugin};
        if (filter_match(filter, fields)) {
            listed.push_back(&entry);
        }
    }

    // sized up front: items point into the other vectors until push_items returns. each item has
    // up to HELP_ACTIONS actions with one argument each, in consecutive slots
    constexpr std::size_t HELP_ACTIONS = 2;
    const std::string use_prefix = host_text("Use prefix");
    const std::string copy_name = host_text("Copy name");
    std::vector<std::string> subtitles(listed.size());
    std::vector<kbl_str> args(listed.size() * HELP_ACTIONS);
    std::vector<kbl_action> actions(listed.size() * HELP_ACTIONS);
    std::vector<kbl_item> items(listed.size());
    for (std::size_t i = 0; i < listed.size(); ++i) {
        const catalog_entry &entry = *listed[i];
        subtitles[i] = help_subtitle(entry);
        const std::string_view prefix = help_completion(entry.triggers);

        kbl_item &item = items[i];
        item.key = str_from(entry.name);
        item.title = str_from(entry.title);
        item.subtitle = str_from(subtitles[i]);
        item.completion = str_from(prefix);
        item.actions = &actions[i * HELP_ACTIONS];

        const auto add_action = [&](std::string_view label, u32 kind, std::string_view arg) {
            const std::size_t slot = i * HELP_ACTIONS + item.action_count;
            args[slot] = str_from(arg);
            actions[slot].label = str_from(label);
            actions[slot].kind = kind;
            actions[slot].args = &args[slot];
            actions[slot].arg_count = 1;
            ++item.action_count;
        };
        if (!prefix.empty()) {
            add_action(use_prefix, KBL_ACTION_SET_QUERY, prefix);
        }
        add_action(copy_name, KBL_ACTION_COPY, entry.name);
    }
    s->host->push_items(s->instance, generation, items.data(), static_cast<u32>(items.size()));
}

u32 help_invoke(void *, kbl_str, kbl_str) {
    return KBL_INVOKE_HIDE;
}

constexpr kbl_plugin make_plugin(
    std::string_view id, std::string_view name, std::string_view description,
    bool (*create)(const kbl_host *, kbl_instance *, void **), void (*query)(void *, u64, const kbl_match *),
    u32 (*invoke)(void *, kbl_str, kbl_str)) {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from(id);
    plugin.name = str_from(name);
    plugin.description = str_from(description);
    plugin.create = create;
    plugin.destroy = builtin_destroy;
    plugin.query = query;
    plugin.invoke = invoke;
    return plugin;
}

constexpr kbl_plugin QUIT_PLUGIN =
    make_plugin("quit", "Quit", QUIT_ITEM.subtitle, quit_create, single_query, single_invoke);

constexpr kbl_plugin RELOAD_PLUGIN =
    make_plugin("reload", "Reload", RELOAD_ITEM.subtitle, reload_create, single_query, single_invoke);

constexpr kbl_plugin HELP_PLUGIN =
    make_plugin("help", "Help", "List the configured instances", help_create, help_query, help_invoke);

constexpr host_builtin BUILTINS[] = {
    {"quit", &QUIT_PLUGIN},
    {"reload", &RELOAD_PLUGIN},
    {"help", &HELP_PLUGIN},
};

} // namespace

std::span<const host_builtin> builtin_table() {
    return BUILTINS;
}
