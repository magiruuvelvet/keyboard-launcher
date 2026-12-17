#include "plugins/builtin/builtin.h"

#include "core/catalog.h"
#include "core/config.h"
#include "core/filter.h"
#include "core/i18n.h"
#include "core/instance.h"
#include "core/plugin_abi.h"
#include "core/privileged.h"
#include "core/results.h"
#include "core/str.h"
#include "core/types.h"
#include "core/yaml_doc.h"

#include <fmt/format.h>

#include <cstddef>
#include <iterator>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

std::string host_text(std::string_view text) {
    return i18n_text(I18N_HOST_DOMAIN, "", text);
}

enum builtin_kind {
    BUILTIN_QUIT,
    BUILTIN_RELOAD,
    BUILTIN_HELP,
    BUILTIN_COUNT,
};

// one item whose invoke hands request to the host. title, subtitle and label are source texts
struct single_item final {
    std::string_view key;
    std::string_view title;
    std::string_view subtitle; // also the plugin description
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

// in builtin_kind order. name and description are source texts
struct builtin_spec final {
    std::string_view id;
    std::string_view name;
    std::string_view description;
    const single_item *item; // null for help
};

constexpr builtin_spec SPECS[BUILTIN_COUNT] = {
    {"quit", "Quit", QUIT_ITEM.subtitle, &QUIT_ITEM},
    {"reload", "Reload", RELOAD_ITEM.subtitle, &RELOAD_ITEM},
    {"help", "Help", "List the configured instances", nullptr},
};

constexpr std::string_view ROOT = "builtin";
constexpr std::string_view ROOTS[] = {ROOT};

// value is covered by ROOT. false with error for anything but "builtin.<id>" of a known id
bool find_kind(std::string_view value, builtin_kind *out, std::string *error) {
    if (value.size() <= ROOT.size()) {
        *error = fmt::format("'{}' needs an id, such as {}.help", value, ROOT);
        return false;
    }
    const std::string_view id = value.substr(ROOT.size() + 1);
    for (std::size_t i = 0; i < std::size(SPECS); ++i) {
        if (SPECS[i].id == id) {
            *out = static_cast<builtin_kind>(i);
            return true;
        }
    }
    *error = fmt::format("unknown builtin '{}'", id);
    return false;
}

bool builtin_accept(std::string_view value, privileged_texts *out, std::string *error) {
    builtin_kind kind = BUILTIN_QUIT;
    if (!find_kind(value, &kind, error)) {
        return false;
    }
    out->name.assign(SPECS[kind].name);
    out->description.assign(SPECS[kind].description);
    out->domain.assign(I18N_HOST_DOMAIN);
    return true;
}

void builtin_validate(const config_instance &instance, std::vector<config_diagnostic> *out) {
    kbl_yaml_node root{};
    if (yaml_doc_node(instance.settings_doc.get(), 0, &root) && root.kind == KBL_YAML_MAPPING) {
        for (u32 i = 0; i < root.count; ++i) {
            kbl_yaml_node entry{};
            if (yaml_doc_node(instance.settings_doc.get(), root.first_child + i, &entry)) {
                out->push_back(
                    config_diagnostic{entry.line, fmt::format("settings: unknown key '{}'", str_view(entry.key))});
            }
        }
    }

    // help filters by the text after its prefix. any other trigger would list every instance for
    // queries meant for other instances
    builtin_kind kind = BUILTIN_QUIT;
    std::string error;
    if (!find_kind(instance.plugin, &kind, &error) || kind != BUILTIN_HELP) {
        return;
    }
    for (std::size_t t = 0; t < instance.triggers.size(); ++t) {
        const config_trigger &trigger = instance.triggers[t];
        if (trigger.match != trigger_match::prefix) {
            out->push_back(
                config_diagnostic{
                    trigger.line, fmt::format("triggers[{}].match: {} accepts only prefix", t, instance.plugin)});
        }
    }
}

struct builtin_state final {
    kbl_instance *instance;
    builtin_kind kind;
};

bool builtin_create(kbl_instance *instance, const config_instance &source, void **state) {
    builtin_kind kind = BUILTIN_QUIT;
    std::string error;
    if (!find_kind(source.plugin, &kind, &error)) {
        instance_log(instance, error);
        return false;
    }
    *state = new (std::nothrow) builtin_state{instance, kind};
    return *state != nullptr;
}

void builtin_destroy(void *state) {
    delete static_cast<builtin_state *>(state);
}

result_action make_action(std::string label, action_kind kind, std::string_view arg) {
    result_action action;
    action.label = std::move(label);
    action.kind = kind;
    action.args.emplace_back(arg);
    return action;
}

void single_query(const builtin_state &s, u64 generation) {
    const single_item &spec = *SPECS[s.kind].item;
    result_item item;
    item.key.assign(spec.key);
    item.title = host_text(spec.title);
    item.subtitle = host_text(spec.subtitle);
    item.image = item_image{image_kind::icon, std::string{spec.image}};
    item.actions.push_back(make_action(host_text(spec.label), action_kind::invoke, spec.key));
    std::vector<result_item> items;
    items.push_back(std::move(item));
    instance_push(s.instance, generation, std::move(items));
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

void help_query(const builtin_state &s, u64 generation, const privileged_match &match) {
    const std::optional<std::string> *capture = match.captures.size() > 1 ? &match.captures[1] : nullptr;
    const kbl_str filter = capture != nullptr && capture->has_value() ? str_from(**capture) : str_from("");
    const std::vector<catalog_entry> entries = instance_catalog(s.instance)->snapshot();

    const std::string use_prefix = host_text("Use prefix");
    const std::string copy_name = host_text("Copy name");
    std::vector<result_item> items;
    for (const catalog_entry &entry : entries) {
        const kbl_str fields[] = {str_from(entry.name), str_from(entry.title), str_from(entry.plugin)};
        if (!filter_match(filter, fields, static_cast<u32>(std::size(fields)))) {
            continue;
        }
        const std::string_view prefix = help_completion(entry.triggers);
        result_item &item = items.emplace_back();
        item.key = entry.name;
        item.title = entry.title;
        item.subtitle = help_subtitle(entry);
        item.completion.assign(prefix);
        if (!prefix.empty()) {
            item.actions.push_back(make_action(use_prefix, action_kind::set_query, prefix));
        }
        item.actions.push_back(make_action(copy_name, action_kind::copy, entry.name));
    }
    instance_push(s.instance, generation, std::move(items));
}

void builtin_query(void *state, u64 generation, const privileged_match &match) {
    const builtin_state &s = *static_cast<const builtin_state *>(state);
    if (s.kind == BUILTIN_HELP) {
        help_query(s, generation, match);
    } else {
        single_query(s, generation);
    }
}

invoke_disposition builtin_invoke(void *state, std::string_view action_id, std::string_view) {
    const builtin_state &s = *static_cast<const builtin_state *>(state);
    const single_item *item = SPECS[s.kind].item;
    if (item != nullptr && action_id == item->key) {
        instance_request(s.instance, item->request);
    }
    return invoke_disposition::hide;
}

constexpr privileged_plugin BUILTIN_PLUGIN = {
    ROOTS,
    builtin_accept,
    builtin_validate,
    builtin_create,
    builtin_destroy,
    builtin_query,
    nullptr,
    builtin_invoke,
    nullptr,
};

} // namespace

const privileged_plugin &builtin_plugin() {
    return BUILTIN_PLUGIN;
}
