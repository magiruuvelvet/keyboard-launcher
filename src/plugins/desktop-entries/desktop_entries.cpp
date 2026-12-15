#include "core/plugin_abi.h"
#include "core/str.h"
#include "core/types.h"
#include "plugins/desktop-entries/desktop_exec.h"
#include "plugins/desktop-entries/desktop_file.h"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include <dirent.h>
#include <sys/stat.h>

namespace {

constexpr std::string_view DESKTOP_SUFFIX = ".desktop";
constexpr std::string_view DEFAULT_ICON = "application-x-executable";
constexpr std::string_view LAUNCHER_PLACEHOLDER = "{desktop}";
constexpr std::string_view TERMINAL_PLACEHOLDER = "{argv}";
constexpr std::size_t NO_SLOT = static_cast<std::size_t>(-1);

// a configured argv with at most one placeholder slot
struct argv_template final {
    std::vector<std::string> argv;
    std::size_t slot = NO_SLOT;
};

struct app_action final {
    std::string label; // empty for "Launch", which is translated per query
    std::vector<std::string> argv;
    std::string cwd;
};

struct app final {
    std::string key; // the file name
    std::string title;
    std::string name;           // the unlocalized Name, which the filter reads
    std::string name_localized; // the Name[...] the lookup chose, empty for none
    std::string subtitle;
    std::string image;
    u32 image_kind = KBL_IMAGE_ICON;
    std::vector<app_action> actions; // spawns, Launch first
    std::string command;             // Launch as a shell command, copied by the last action
};

struct desktop_entries_state final {
    const kbl_host *host;
    kbl_instance *instance;
    std::vector<std::string> directories;
    std::optional<argv_template> launcher;
    std::optional<argv_template> terminal;
    std::vector<std::string> locales;
    bool scanned = false;
    std::vector<app> apps;
};

// reads a list setting into a template. placeholder may stand alone in a slot other than the
// first, or also inside other text when embedded. false with the reason
bool read_template(
    const desktop_entries_state &s, std::string_view key, std::string_view placeholder, bool embedded,
    std::optional<argv_template> *out, std::string *error) {
    u32 count = 0;

    if (!s.host->setting_count(s.instance, str_from(key), &count)) {
        return true;
    }

    const std::string name{key};
    if (count == 0) {
        *error = name + " is an empty list";
        return false;
    }

    argv_template tpl;
    for (u32 i = 0; i < count; ++i) {
        kbl_str value{};

        if (!s.host->setting(s.instance, str_from(key), i, &value)) {
            *error = name + " changed while being read";
            return false;
        }

        const std::string_view slot = str_view(value);
        const bool has_placeholder = slot.find(placeholder) != std::string_view::npos;

        if (i == 0) {
            if (slot.empty()) {
                *error = name + " has an empty program";
                return false;
            }
            if (has_placeholder) {
                *error = name + " has " + std::string{placeholder} + " in its program";
                return false;
            }
            tpl.argv.push_back(str_expand_path(s.host, s.instance, slot));
            if (tpl.argv.back().empty()) {
                *error = name + " has a program that is no valid path";
                return false;
            }
            continue;
        }

        if (has_placeholder) {
            if (!embedded && slot != placeholder) {
                *error = name + " has " + std::string{placeholder} + " inside other text";
                return false;
            }
            if (tpl.slot != NO_SLOT) {
                *error = name + " has " + std::string{placeholder} + " in more than one slot";
                return false;
            }
            tpl.slot = i;
        }

        tpl.argv.emplace_back(slot);
    }

    *out = std::move(tpl);
    return true;
}

// the launcher argv for an entry's path, replacing every placeholder in the slot once
std::vector<std::string> launcher_argv(const argv_template &tpl, std::string_view path) {
    std::vector<std::string> argv = tpl.argv;
    if (tpl.slot == NO_SLOT) {
        argv.emplace_back(path);
        return argv;
    }

    const std::string_view slot = tpl.argv[tpl.slot];
    std::string replaced;
    std::size_t pos = 0;

    while (true) {
        const std::size_t found = slot.find(LAUNCHER_PLACEHOLDER, pos);
        if (found == std::string_view::npos) {
            replaced.append(slot.substr(pos));
            break;
        }

        replaced.append(slot.substr(pos, found - pos)).append(path);
        pos = found + LAUNCHER_PLACEHOLDER.size();
    }

    argv[tpl.slot] = std::move(replaced);
    return argv;
}

// the terminal argv running command, which takes the placeholder slot or is appended
std::vector<std::string> terminal_argv(const argv_template &tpl, const std::vector<std::string> &command) {
    const std::size_t split = tpl.slot == NO_SLOT ? tpl.argv.size() : tpl.slot;
    std::vector<std::string> argv(tpl.argv.begin(), tpl.argv.begin() + static_cast<std::ptrdiff_t>(split));
    argv.insert(argv.end(), command.begin(), command.end());

    if (tpl.slot != NO_SLOT) {
        argv.insert(argv.end(), tpl.argv.begin() + static_cast<std::ptrdiff_t>(split) + 1, tpl.argv.end());
    }

    return argv;
}

bool read_settings(desktop_entries_state *s, std::string *error) {
    for (u32 i = 0;; ++i) {
        kbl_str value{};
        if (!s->host->setting(s->instance, str_from("directories"), i, &value)) {
            break;
        }

        std::string dir = str_setting_path(s->host, s->instance, "directories", i);
        if (dir.empty()) {
            *error = "directories[" + std::to_string(i) + "] is no valid path";
            return false;
        }

        s->directories.push_back(std::move(dir));
    }

    if (s->directories.empty()) {
        *error = "directories is required";
        return false;
    }

    if (!read_template(*s, "launcher", LAUNCHER_PLACEHOLDER, true, &s->launcher, error) ||
        !read_template(*s, "terminal", TERMINAL_PLACEHOLDER, false, &s->terminal, error)) {
        return false;
    }

    std::vector<std::string> languages;
    kbl_str tag{};

    for (u32 i = 0; s->host->language(s->instance, i, &tag); ++i) {
        languages.emplace_back(str_view(tag));
    }

    s->locales = desktop_locales(languages);
    return true;
}

std::optional<std::string> read_file(const std::string &path) {
    std::FILE *file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return std::nullopt;
    }

    std::string out;
    char buffer[4096];
    std::size_t n = 0;

    while ((n = std::fread(buffer, 1, sizeof(buffer), file)) > 0) {
        out.append(buffer, n);
    }

    const bool failed = std::ferror(file) != 0;
    std::fclose(file);

    if (failed) {
        return std::nullopt;
    }

    return out;
}

// an entry's Icon as an image. false with the reason for a relative path, which takes the default
bool icon_image(const desktop_entries_state &s, std::string_view raw, app *a, std::string *problem) {
    a->image = DEFAULT_ICON;
    a->image_kind = KBL_IMAGE_ICON;
    if (raw.empty()) {
        return true;
    }

    const std::string expanded = str_expand_path(s.host, s.instance, raw);
    if (expanded.starts_with('/')) {
        a->image = expanded;
        a->image_kind = KBL_IMAGE_FILE;
        return true;
    }

    if (!expanded.empty() && expanded.find('/') == std::string::npos) {
        a->image = expanded;
        return true;
    }

    *problem = "Icon " + std::string{raw} + " is a relative path";
    return false;
}

// the spawn argv of an Exec value, wrapped in the terminal for a terminal entry
bool exec_argv(
    const desktop_entries_state &s, std::string_view exec, const desktop_exec_fields &fields, bool in_terminal,
    std::vector<std::string> *out) {
    if (!desktop_exec_argv(exec, fields, out)) {
        return false;
    }

    if (in_terminal) {
        *out = terminal_argv(*s.terminal, *out);
    }

    return true;
}

// the desktop actions of an entry, logging each one left out
void add_desktop_actions(
    const desktop_entries_state &s, const desktop_file &file, const std::string &path,
    const desktop_exec_fields &fields, bool in_terminal, const std::string &cwd, app *a) {
    const std::vector<std::string> ids = desktop_action_ids(desktop_unescape(file.entry.actions));

    for (const std::string &id : ids) {
        // the last slot stays free for "Copy command"
        if (a->actions.size() + 1 >= KBL_MAX_ACTIONS) {
            s.host->log(s.instance, str_from(path + ": action " + id + " exceeds the action limit and is left out"));
            continue;
        }

        const auto same_id = [&id](const std::pair<std::string, desktop_group> &action) {
            return action.first == id;
        };

        const auto found = std::find_if(file.actions.begin(), file.actions.end(), same_id);
        if (found == file.actions.end()) {
            s.host->log(s.instance, str_from(path + ": action " + id + " has no group and is left out"));
            continue;
        }

        const desktop_group &group = found->second;
        if (group.name.plain.empty() || group.exec.empty()) {
            s.host->log(s.instance, str_from(path + ": action " + id + " lacks Name or Exec and is left out"));
            continue;
        }

        app_action action;
        action.label = desktop_unescape(group.name.value());
        action.cwd = cwd;
        if (!exec_argv(s, group.exec, fields, in_terminal, &action.argv)) {
            s.host->log(s.instance, str_from(path + ": action " + id + " has an invalid Exec and is left out"));
            continue;
        }

        a->actions.push_back(std::move(action));
    }
}

// the item of one entry file, nullopt for a skipped entry
std::optional<app> load_entry(const desktop_entries_state &s, const std::string &path, std::string_view file_name) {
    const std::optional<std::string> text = read_file(path);
    if (!text.has_value()) {
        s.host->log(s.instance, str_from(path + ": cannot read the file: " + std::strerror(errno)));
        return std::nullopt;
    }

    desktop_file file;
    std::string problem;
    if (!desktop_file_parse(*text, s.locales, &file, &problem)) {
        s.host->log(s.instance, str_from(path + ": skipped, " + problem));
        return std::nullopt;
    }

    const desktop_group &entry = file.entry;
    if (desktop_unescape(entry.hidden) == "true") {
        return std::nullopt;
    }

    const bool in_terminal = desktop_unescape(entry.terminal) == "true";
    if (in_terminal && !s.terminal.has_value()) {
        return std::nullopt;
    }

    if (!file.has_entry || desktop_unescape(entry.type) != "Application") {
        s.host->log(s.instance, str_from(path + ": skipped, Type is not Application"));
        return std::nullopt;
    }

    if (entry.name.plain.empty() || entry.exec.empty()) {
        s.host->log(s.instance, str_from(path + ": skipped, Name or Exec is missing"));
        return std::nullopt;
    }

    app a;
    a.key = file_name;
    a.title = desktop_unescape(entry.name.value());
    a.name = desktop_unescape(entry.name.plain);
    a.name_localized = desktop_unescape(entry.name.selected);
    a.subtitle = desktop_unescape(entry.generic_name.value());

    const std::string icon = desktop_unescape(entry.icon);
    if (!icon_image(s, icon, &a, &problem)) {
        s.host->log(s.instance, str_from(path + ": " + problem));
    }

    // a relative Path leaves out every action that spawns an Exec
    std::string cwd;
    bool spawns_exec = true;
    const std::string work_dir = desktop_unescape(entry.path);

    if (!work_dir.empty()) {
        cwd = str_expand_path(s.host, s.instance, work_dir);
        if (!cwd.starts_with('/')) {
            if (!s.launcher.has_value()) {
                s.host->log(s.instance, str_from(path + ": skipped, Path " + work_dir + " is relative"));
                return std::nullopt;
            }
            s.host->log(
                s.instance, str_from(path + ": Path " + work_dir + " is relative, the desktop actions are left out"));
            spawns_exec = false;
            cwd.clear();
        }
    }

    const desktop_exec_fields fields{a.title, icon, path};
    app_action launch;

    if (s.launcher.has_value()) {
        launch.argv = launcher_argv(*s.launcher, path);
    } else if (exec_argv(s, entry.exec, fields, in_terminal, &launch.argv)) {
        launch.cwd = cwd;
    } else {
        s.host->log(s.instance, str_from(path + ": skipped, Exec is invalid"));
        return std::nullopt;
    }

    // a pasted command runs where the spawn would
    if (!launch.cwd.empty()) {
        a.command = "cd -- ";
        str_append_shell_word(&a.command, launch.cwd);
        a.command.append(" && ");
    }
    a.command.append(str_shell_command(launch.argv));
    a.actions.push_back(std::move(launch));

    if (spawns_exec) {
        add_desktop_actions(s, file, path, fields, in_terminal, cwd, &a);
    }

    return a;
}

bool regular_file(const std::string &path) {
    struct stat info{};
    return ::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode);
}

// reads every directory into the state's apps. the directories that can't be read go to failed
void scan(desktop_entries_state *s, std::vector<std::string> *failed) {
    s->apps.clear();
    std::unordered_set<std::string> taken; // file names a former directory holds

    for (const std::string &dir_path : s->directories) {
        DIR *dir = ::opendir(dir_path.c_str());
        if (dir == nullptr) {
            s->host->log(s->instance, str_from("cannot read " + dir_path + ": " + std::strerror(errno)));
            failed->push_back(dir_path);
            continue;
        }

        std::vector<std::string> names;
        while (const dirent *entry = ::readdir(dir)) {
            const std::string_view name = entry->d_name;
            if (name.ends_with(DESKTOP_SUFFIX) &&
                !taken.contains(std::string{name}) &&
                regular_file(str_path_join(dir_path, name))) {
                names.emplace_back(name);
            }
        }
        ::closedir(dir);

        for (std::string &name : names) {
            std::optional<app> a = load_entry(*s, str_path_join(dir_path, name), name);
            if (a.has_value()) {
                s->apps.push_back(std::move(*a));
            }
            taken.insert(std::move(name));
        }
    }

    std::sort(s->apps.begin(), s->apps.end(), [](const app &a, const app &b) {
        return a.title != b.title ? a.title < b.title : a.key < b.key;
    });
}

bool desktop_entries_create(const kbl_host *host, kbl_instance *instance, void **state) {
    desktop_entries_state *s = new (std::nothrow) desktop_entries_state{};
    if (s == nullptr) {
        host->log(instance, str_from("out of memory"));
        return false;
    }
    s->host = host;
    s->instance = instance;

    std::string error;
    if (!read_settings(s, &error)) {
        host->log(instance, str_from(error));
        delete s;
        return false;
    }

    *state = s;
    return true;
}

void desktop_entries_destroy(void *state) {
    delete static_cast<desktop_entries_state *>(state);
}

bool app_matches(const desktop_entries_state &s, const app &a, std::string_view filter) {
    const kbl_str fields[] = {str_from(a.name), str_from(a.name_localized)};
    return s.host->filter_match(str_from(filter), fields, 2);
}

void desktop_entries_query(void *state, u64 generation, const kbl_match *match) {
    desktop_entries_state &s = *static_cast<desktop_entries_state *>(state);
    s.host->set_layout(s.instance, generation, KBL_LAYOUT_LIST);

    if (!s.scanned) {
        std::vector<std::string> failed;
        scan(&s, &failed);
        s.scanned = failed.empty();
        for (const std::string &dir : failed) {
            const kbl_arg args[] = {{str_from("path"), str_from(dir)}};
            str_diagnostic(s.host, s.instance, generation, "Cannot read the directory {path}", args);
        }
    }

    const bool captured = match->capture_count > 1 && match->capture_set[1];
    const std::string_view filter = captured ? str_view(match->captures[1]) : std::string_view{};
    const u32 cap = s.host->item_cap(s.instance);

    std::vector<const app *> matched;
    std::size_t action_count = 0;
    std::size_t arg_count = 0;

    for (const app &a : s.apps) {
        if (matched.size() >= cap) {
            break;
        }
        if (app_matches(s, a, filter)) {
            matched.push_back(&a);
            action_count += a.actions.size() + 1; // the spawns and "Copy command"
            arg_count += 1;
            for (const app_action &action : a.actions) {
                arg_count += action.argv.size();
            }
        }
    }

    if (matched.empty()) {
        return;
    }

    const std::string launch_label = str_translate(s.host, s.instance, "Launch");
    const std::string copy_label = str_translate(s.host, s.instance, "Copy command");

    // sized up front, items point into actions and actions into args
    std::vector<kbl_str> args;
    args.reserve(arg_count);
    std::vector<kbl_action> actions;
    actions.reserve(action_count);
    std::vector<kbl_item> items(matched.size());

    for (std::size_t i = 0; i < matched.size(); ++i) {
        const app &a = *matched[i];
        const std::size_t first_action = actions.size();
        for (const app_action &source : a.actions) {
            const std::size_t first_arg = args.size();
            for (const std::string &arg : source.argv) {
                args.push_back(str_from(arg));
            }
            kbl_action action{};
            action.label = str_from(source.label.empty() ? launch_label : source.label);
            action.kind = KBL_ACTION_SPAWN;
            action.args = args.data() + first_arg;
            action.arg_count = static_cast<u32>(source.argv.size());
            action.cwd = str_from(source.cwd);
            actions.push_back(action);
        }

        kbl_action copy{};
        copy.label = str_from(copy_label);
        copy.kind = KBL_ACTION_COPY;
        copy.args = &args.emplace_back(str_from(a.command));
        copy.arg_count = 1;
        actions.push_back(copy);

        kbl_item &item = items[i];
        item.key = str_from(a.key);
        item.title = str_from(a.title);
        item.subtitle = str_from(a.subtitle);
        item.image = str_from(a.image);
        item.image_kind = a.image_kind;
        item.actions = actions.data() + first_action;
        item.action_count = static_cast<u32>(actions.size() - first_action);
    }

    s.host->push_items(s.instance, generation, items.data(), static_cast<u32>(items.size()));
}

u32 desktop_entries_invoke(void *, kbl_str, kbl_str) {
    return KBL_INVOKE_HIDE;
}

constexpr kbl_plugin DESKTOP_ENTRIES_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("desktop-entries");
    plugin.name = str_from("Desktop entries");
    plugin.description = str_from("Applications from desktop entry files in configured directories");
    plugin.create = desktop_entries_create;
    plugin.destroy = desktop_entries_destroy;
    plugin.query = desktop_entries_query;
    plugin.invoke = desktop_entries_invoke;
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &DESKTOP_ENTRIES_PLUGIN;
}
