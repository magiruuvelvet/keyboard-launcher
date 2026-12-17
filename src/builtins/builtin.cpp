#include "builtins/builtin.h"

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
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

std::string host_text(std::string_view text) {
    return i18n_text(I18N_HOST_DOMAIN, "", text);
}

enum builtin_command {
    BUILTIN_HELP,
    BUILTIN_QUIT,
    BUILTIN_RELOAD,
    BUILTIN_COUNT, // also marks an entry without a valid command
};

constexpr std::string_view COMMAND_NAMES[BUILTIN_COUNT] = {"help", "quit", "reload"};
constexpr std::string_view COMMAND_EXPECTED = "expected one of help, quit, reload";

// a command with one item whose invoke hands request to the host. title, subtitle and label are
// source texts
struct single_item final {
    std::string_view key;
    std::string_view title;
    std::string_view subtitle;
    std::string_view image; // an icon theme name
    std::string_view label;
    host_request request;
};

constexpr single_item SINGLE_ITEMS[] = {
    {
        "quit",
        "Quit keyboard-launcher",
        "Terminate the resident process",
        "application-exit",
        "Quit",
        host_request::quit,
    },
    {
        "reload",
        "Reload keyboard-launcher",
        "Reload the configuration and every instance",
        "view-refresh",
        "Reload",
        host_request::reload,
    },
};

// nullptr for help
const single_item *find_single_item(builtin_command command) {
    switch (command) {
        case BUILTIN_QUIT:
            return &SINGLE_ITEMS[0];
        case BUILTIN_RELOAD:
            return &SINGLE_ITEMS[1];
        case BUILTIN_HELP:
        case BUILTIN_COUNT:
        default:
            return nullptr;
    }
}

constexpr std::string_view ROOT = "builtin";
constexpr std::string_view ROOTS[] = {ROOT};

// instance names exclude ':', which keeps help keys apart from "quit" and "reload"
constexpr std::string_view HELP_KEY_PREFIX = "help:";

struct command_entry final {
    builtin_command command = BUILTIN_COUNT;
    std::string alias;
};

void report(std::vector<config_diagnostic> *out, u32 line, std::string message) {
    if (out != nullptr) {
        out->push_back(config_diagnostic{line, std::move(message)});
    }
}

// false with diagnostics for a malformed entry. out->command is set whenever the command itself
// is valid, which lets a later entry still count as a duplicate of a malformed one
bool read_command(
    const kbl_yaml_doc *doc, const kbl_yaml_node &entry, std::string_view where, command_entry *out,
    std::vector<config_diagnostic> *diagnostics) {
    if (entry.kind != KBL_YAML_MAPPING) {
        report(diagnostics, entry.line, fmt::format("{}: expected a mapping", where));
        return false;
    }
    bool ok = true;
    bool has_command = false;
    bool has_alias = false;
    for (u32 i = 0; i < entry.count; ++i) {
        kbl_yaml_node child{};
        if (!yaml_doc_node(doc, entry.first_child + i, &child)) {
            continue;
        }
        const std::string_view key = str_view(child.key);
        if (key == "command") {
            has_command = true;
            for (std::size_t c = 0; c < std::size(COMMAND_NAMES); ++c) {
                if (child.kind == KBL_YAML_SCALAR && str_view(child.scalar) == COMMAND_NAMES[c]) {
                    out->command = static_cast<builtin_command>(c);
                }
            }
            if (out->command == BUILTIN_COUNT) {
                report(diagnostics, child.line, fmt::format("{}.command: {}", where, COMMAND_EXPECTED));
                ok = false;
            }
        } else if (key == "alias") {
            if (child.kind != KBL_YAML_SCALAR) {
                report(diagnostics, child.line, fmt::format("{}.alias: expected a string", where));
                ok = false;
            } else if (child.scalar.len == 0) {
                report(diagnostics, child.line, fmt::format("{}.alias: must not be empty", where));
                ok = false;
            } else {
                out->alias.assign(str_view(child.scalar));
                has_alias = true;
            }
        } else {
            report(diagnostics, child.line, fmt::format("{}: unknown key '{}'", where, key));
            ok = false;
        }
    }
    if (!has_command) {
        report(diagnostics, entry.line, fmt::format("{}: missing key 'command'", where));
        return false;
    }
    if (ok && !has_alias) {
        out->alias.assign(COMMAND_NAMES[out->command]);
    }
    return ok;
}

// the well-formed, first-listed commands of settings in order. diagnostics may be null, as for an
// already validated configuration
void read_commands(
    const kbl_yaml_doc *doc, std::vector<command_entry> *out, std::vector<config_diagnostic> *diagnostics) {
    kbl_yaml_node root{};
    if (!yaml_doc_node(doc, 0, &root) || root.kind != KBL_YAML_MAPPING) {
        return;
    }
    for (u32 i = 0; i < root.count; ++i) {
        kbl_yaml_node list{};
        if (!yaml_doc_node(doc, root.first_child + i, &list)) {
            continue;
        }
        if (str_view(list.key) != "commands") {
            report(diagnostics, list.line, fmt::format("settings: unknown key '{}'", str_view(list.key)));
            continue;
        }
        if (list.kind == KBL_YAML_NULL) {
            continue;
        }
        if (list.kind != KBL_YAML_SEQUENCE) {
            report(diagnostics, list.line, "settings.commands: expected a sequence");
            continue;
        }

        u32 listed_at[BUILTIN_COUNT] = {};
        bool listed[BUILTIN_COUNT] = {};
        for (u32 e = 0; e < list.count; ++e) {
            kbl_yaml_node entry{};
            if (!yaml_doc_node(doc, list.first_child + e, &entry)) {
                continue;
            }
            const std::string where = fmt::format("settings.commands[{}]", e);
            command_entry parsed;
            const bool ok = read_command(doc, entry, where, &parsed, diagnostics);
            if (parsed.command == BUILTIN_COUNT) {
                continue;
            }
            if (listed[parsed.command]) {
                report(
                    diagnostics, entry.line,
                    fmt::format(
                        "{}.command: '{}' is already listed by settings.commands[{}]", where,
                        COMMAND_NAMES[parsed.command], listed_at[parsed.command]));
                continue;
            }
            listed[parsed.command] = true;
            listed_at[parsed.command] = e;
            if (ok) {
                out->push_back(std::move(parsed));
            }
        }
    }
}

bool builtin_accept(std::string_view value, privileged_texts *out, std::string *error) {
    if (value != ROOT) {
        *error = fmt::format("unknown builtin '{}', {} takes its commands as settings", value, ROOT);
        return false;
    }
    out->name.assign("Builtin");
    out->description.assign("Builtin host commands");
    out->domain.assign(I18N_HOST_DOMAIN);
    return true;
}

void builtin_validate(const config_instance &instance, std::vector<config_diagnostic> *out) {
    std::vector<command_entry> ignored;
    read_commands(instance.settings_doc.get(), &ignored, out);

    // aliases route queries to commands, which a narrower trigger would only cut off
    for (std::size_t t = 0; t < instance.triggers.size(); ++t) {
        const config_trigger &trigger = instance.triggers[t];
        if (trigger.match != trigger_match::any) {
            out->push_back(
                config_diagnostic{trigger.line, fmt::format("triggers[{}].match: {} accepts only any", t, ROOT)});
        }
    }
}

struct builtin_state final {
    kbl_instance *instance;
    std::vector<command_entry> commands;
};

bool builtin_create(kbl_instance *instance, const config_instance &source, void **state) {
    builtin_state *s = new (std::nothrow) builtin_state{instance, {}};
    if (s == nullptr) {
        return false;
    }
    read_commands(source.settings_doc.get(), &s->commands, nullptr);
    *state = s;
    return true;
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

void add_single_item(const single_item &spec, std::vector<result_item> *items) {
    result_item &item = items->emplace_back();
    item.key.assign(spec.key);
    item.title = host_text(spec.title);
    item.subtitle = host_text(spec.subtitle);
    item.image = item_image{image_kind::icon, std::string{spec.image}};
    item.actions.push_back(make_action(host_text(spec.label), action_kind::invoke, spec.key));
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
            out += STR_SUBTITLE_SEPARATOR;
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

void add_help_items(const builtin_state &s, std::string_view filter, std::vector<result_item> *items) {
    const std::vector<catalog_entry> entries = instance_catalog(s.instance)->snapshot();
    const std::string use_prefix = host_text("Use prefix");
    const std::string copy_name = host_text("Copy instance name");
    const std::string copy_plugin = host_text("Copy plugin name");
    for (const catalog_entry &entry : entries) {
        const kbl_str fields[] = {str_from(entry.name), str_from(entry.title), str_from(entry.plugin)};
        if (!filter_match(str_from(filter), fields, static_cast<u32>(std::size(fields)))) {
            continue;
        }
        const std::string_view prefix = help_completion(entry.triggers);
        result_item &item = items->emplace_back();
        item.key = fmt::format("{}{}", HELP_KEY_PREFIX, entry.name);
        item.title = entry.title;
        item.subtitle = help_subtitle(entry);
        item.completion.assign(prefix);
        if (!prefix.empty()) {
            item.actions.push_back(make_action(use_prefix, action_kind::set_query, prefix));
        }
        item.actions.push_back(make_action(copy_name, action_kind::copy, entry.name));
        item.actions.push_back(make_action(copy_plugin, action_kind::copy, entry.plugin_value));
    }
}

void builtin_query(void *state, u64 generation, const privileged_match &match) {
    const builtin_state &s = *static_cast<const builtin_state *>(state);
    std::vector<result_item> items;
    for (const command_entry &entry : s.commands) {
        if (entry.command == BUILTIN_HELP) {
            if (match.query.starts_with(entry.alias)) {
                add_help_items(s, match.query.substr(entry.alias.size()), &items);
            }
        } else if (const single_item *spec = find_single_item(entry.command); spec != nullptr) {
            if (match.query == entry.alias) {
                add_single_item(*spec, &items);
            }
        }
    }
    instance_push(s.instance, generation, std::move(items));
}

invoke_disposition builtin_invoke(void *state, std::string_view action_id, std::string_view) {
    const builtin_state &s = *static_cast<const builtin_state *>(state);
    for (const single_item &spec : SINGLE_ITEMS) {
        if (action_id == spec.key) {
            instance_request(s.instance, spec.request);
        }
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
