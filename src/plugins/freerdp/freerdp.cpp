#include "core/plugin_abi.h"
#include "core/str.h"
#include "core/types.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view DEFAULT_ICON = "preferences-desktop-remote-desktop";
constexpr std::string_view PASSWORD_HINT = " (\xE2\x9A\xBF)"; // U+26BF SQUARED KEY
constexpr std::string_view CLIENTS[] = {"xfreerdp", "wlfreerdp", "sdl-freerdp", "sdl2-freerdp", "sdl3-freerdp"};
constexpr std::string_view SHELL_SAFE_PUNCTUATION = "_@%+=:,./-";
constexpr u32 CONNECTION_ACTIONS = 2;

struct connection final {
    std::string name;
    std::vector<std::string> argv;
    std::string target;   // user@host, which the filter reads
    std::string subtitle; // the target with the password hint
    std::string command;  // argv as a POSIX shell command line
    bool password = false;
};

struct freerdp_state final {
    const kbl_host *host;
    kbl_instance *instance;
    std::string image;
    u32 image_kind = KBL_IMAGE_ICON;
    std::vector<connection> connections;
};

// the last path component, without one trailing '3', identifies a FreeRDP client
bool known_client(std::string_view program) {
    const std::size_t slash = program.rfind('/');
    std::string_view name = slash == std::string_view::npos ? program : program.substr(slash + 1);
    if (name.ends_with('3')) {
        name.remove_suffix(1);
    }
    return std::find(std::begin(CLIENTS), std::end(CLIENTS), name) != std::end(CLIENTS);
}

bool shell_safe(char c) {
    return (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') ||
           str_ascii_digit(c) ||
           SHELL_SAFE_PUNCTUATION.find(c) != std::string_view::npos;
}

void append_shell_word(std::string *out, std::string_view arg) {
    if (!arg.empty() && std::all_of(arg.begin(), arg.end(), shell_safe)) {
        out->append(arg);
        return;
    }
    out->push_back('\'');
    for (const char c : arg) {
        if (c == '\'') {
            out->append("'\\''");
        } else {
            out->push_back(c);
        }
    }
    out->push_back('\'');
}

// fills everything derived from argv. empty on success, otherwise why argv is refused
std::string derive(connection *c) {
    if (!known_client(c->argv[0])) {
        return "argv[0] \"" + c->argv[0] + "\" is no FreeRDP client";
    }

    std::string_view host;
    std::string_view user;
    u32 hosts = 0;
    u32 users = 0;

    for (std::size_t i = 1; i < c->argv.size(); ++i) {
        const std::string_view arg = c->argv[i];
        if (arg.starts_with("/v:")) {
            host = arg.substr(3);
            ++hosts;
        } else if (arg.starts_with("/u:")) {
            user = arg.substr(3);
            ++users;
        } else if (arg.starts_with("/p:")) {
            c->password = true;
        }
    }

    if (hosts != 1) {
        return "argv needs exactly one /v: argument";
    }
    if (host.empty()) {
        return "the /v: argument is empty";
    }
    if (users > 1) {
        return "argv has more than one /u: argument";
    }

    if (!user.empty()) {
        c->target.append(user).push_back('@');
    }

    c->target.append(host);
    c->subtitle = c->target;

    if (c->password) {
        c->subtitle.append(PASSWORD_HINT);
    }

    for (const std::string &arg : c->argv) {
        if (!c->command.empty()) {
            c->command.push_back(' ');
        }
        append_shell_word(&c->command, arg);
    }

    return {};
}

struct file_reader final {
    const kbl_host *host;
    const kbl_yaml_doc *doc;
    std::string path;
    std::string error;
};

bool fail(file_reader *r, u32 line, std::string_view message) {
    r->error = r->path;
    if (line > 0) {
        r->error.append(":").append(std::to_string(line));
    }
    r->error.append(": ").append(message);
    return false;
}

bool read_node(file_reader *r, u32 id, kbl_yaml_node *out) {
    if (!r->host->yaml_node(r->doc, id, out)) {
        return fail(r, 0, "node " + std::to_string(id) + " is outside the document");
    }
    return true;
}

bool read_argv(file_reader *r, const kbl_yaml_node &node, connection *c) {
    if (node.kind != KBL_YAML_SEQUENCE || node.count == 0) {
        return fail(r, node.line, "argv is not a non-empty list");
    }

    for (u32 i = 0; i < node.count; ++i) {
        kbl_yaml_node arg{};
        if (!read_node(r, node.first_child + i, &arg)) {
            return false;
        }
        if (arg.kind != KBL_YAML_SCALAR) {
            return fail(r, arg.line, "argv holds a value that is not a string");
        }
        c->argv.emplace_back(str_view(arg.scalar));
    }

    const std::string refused = derive(c);
    return refused.empty() || fail(r, node.line, refused);
}

bool read_connection(file_reader *r, const kbl_yaml_node &node, connection *c) {
    if (node.kind != KBL_YAML_MAPPING) {
        return fail(r, node.line, "a connection is not a mapping");
    }

    bool has_name = false;
    bool has_argv = false;

    for (u32 i = 0; i < node.count; ++i) {
        kbl_yaml_node entry{};
        if (!read_node(r, node.first_child + i, &entry)) {
            return false;
        }

        const std::string_view key = str_view(entry.key);
        if (key == "name") {
            if (entry.kind != KBL_YAML_SCALAR || entry.scalar.len == 0) {
                return fail(r, entry.line, "name is not a non-empty string");
            }
            c->name = str_view(entry.scalar);
            has_name = true;
        } else if (key == "argv") {
            if (!read_argv(r, entry, c)) {
                return false;
            }
            has_argv = true;
        } else {
            return fail(r, entry.line, "unknown key \"" + std::string{key} + "\"");
        }
    }

    if (!has_name) {
        return fail(r, node.line, "a connection lacks name");
    }

    return has_argv || fail(r, node.line, "a connection lacks argv");
}

bool read_connections(file_reader *r, std::vector<connection> *out) {
    kbl_yaml_node root{};
    if (!read_node(r, 0, &root)) {
        return false;
    }
    if (root.kind != KBL_YAML_MAPPING) {
        return fail(r, root.line, "the file is not a mapping with connections");
    }

    bool has_connections = false;
    for (u32 i = 0; i < root.count; ++i) {
        kbl_yaml_node entry{};
        if (!read_node(r, root.first_child + i, &entry)) {
            return false;
        }
        if (str_view(entry.key) != "connections") {
            return fail(r, entry.line, "unknown key \"" + std::string{str_view(entry.key)} + "\"");
        }
        if (entry.kind != KBL_YAML_SEQUENCE) {
            return fail(r, entry.line, "connections is not a list");
        }
        has_connections = true;

        for (u32 j = 0; j < entry.count; ++j) {
            kbl_yaml_node node{};
            connection c;

            if (!read_node(r, entry.first_child + j, &node) || !read_connection(r, node, &c)) {
                return false;
            }

            const auto same_name = [&c](const connection &other) {
                return other.name == c.name;
            };

            if (std::any_of(out->begin(), out->end(), same_name)) {
                return fail(r, node.line, "duplicate name \"" + c.name + "\"");
            }

            out->push_back(std::move(c));
        }
    }
    return has_connections || fail(r, 0, "connections is required");
}

// false with the reason in error
bool read_settings(const kbl_host *host, kbl_instance *instance, freerdp_state *s, std::string *error) {
    kbl_str icon{};
    if (!host->setting(instance, str_from("icon"), 0, &icon)) {
        s->image = DEFAULT_ICON;
    } else if (icon.len == 0) {
        *error = "icon is empty";
        return false;
    } else if (str_view(icon).find('/') == std::string_view::npos) {
        s->image = str_view(icon);
    } else {
        s->image = str_setting_path(host, instance, "icon");
        s->image_kind = KBL_IMAGE_FILE;
        if (s->image.empty()) {
            *error = "icon is no valid path";
            return false;
        }
    }

    file_reader reader{host, nullptr, str_setting_path(host, instance, "file"), {}};
    if (reader.path.empty()) {
        *error = "file is required";
        return false;
    }

    kbl_yaml_error yaml_error{};
    kbl_yaml_doc *doc = host->yaml_load(instance, str_from(reader.path), &yaml_error);
    if (doc == nullptr) {
        fail(&reader, yaml_error.line, yaml_error.message);
        *error = std::move(reader.error);
        return false;
    }
    reader.doc = doc;
    const bool ok = read_connections(&reader, &s->connections);
    host->yaml_free(instance, doc);

    if (!ok) {
        *error = std::move(reader.error);
    }

    return ok;
}

bool freerdp_create(const kbl_host *host, kbl_instance *instance, void **state) {
    freerdp_state *s = new (std::nothrow) freerdp_state{};
    if (s == nullptr) {
        host->log(instance, str_from("out of memory"));
        return false;
    }
    s->host = host;
    s->instance = instance;

    std::string error;
    if (!read_settings(host, instance, s, &error)) {
        host->log(instance, str_from(error));
        delete s;
        return false;
    }
    *state = s;
    return true;
}

void freerdp_destroy(void *state) {
    delete static_cast<freerdp_state *>(state);
}

bool connection_matches(const freerdp_state &s, const connection &c, std::string_view filter) {
    const kbl_str fields[] = {str_from(c.name), str_from(c.target)};
    return s.host->filter_match(str_from(filter), fields, 2);
}

void freerdp_query(void *state, u64 generation, const kbl_match *match) {
    const freerdp_state &s = *static_cast<const freerdp_state *>(state);
    s.host->set_layout(s.instance, generation, KBL_LAYOUT_LIST);

    const bool captured = match->capture_count > 1 && match->capture_set[1];
    const std::string_view filter = captured ? str_view(match->captures[1]) : std::string_view{};
    const u32 cap = s.host->item_cap(s.instance);

    std::vector<const connection *> matched;
    for (const connection &c : s.connections) {
        if (matched.size() >= cap) {
            break;
        }
        if (connection_matches(s, c, filter)) {
            matched.push_back(&c);
        }
    }
    if (matched.empty()) {
        return;
    }

    const std::string connect_label = str_translate(s.host, s.instance, "Connect");
    const std::string copy_label = str_translate(s.host, s.instance, "Copy command");

    // sized up front, items point into argvs and actions
    std::vector<std::vector<kbl_str>> argvs(matched.size());
    std::vector<kbl_str> commands(matched.size());
    std::vector<kbl_action> actions(matched.size() * CONNECTION_ACTIONS);
    std::vector<kbl_item> items(matched.size());

    for (std::size_t i = 0; i < matched.size(); ++i) {
        const connection &c = *matched[i];
        for (const std::string &arg : c.argv) {
            argvs[i].push_back(str_from(arg));
        }
        commands[i] = str_from(c.command);

        kbl_action *item_actions = &actions[i * CONNECTION_ACTIONS];
        item_actions[0].label = str_from(connect_label);
        item_actions[0].kind = KBL_ACTION_SPAWN;
        item_actions[0].args = argvs[i].data();
        item_actions[0].arg_count = static_cast<u32>(argvs[i].size());

        item_actions[1].label = str_from(copy_label);
        item_actions[1].kind = KBL_ACTION_COPY;
        item_actions[1].flags = c.password ? KBL_ACTION_SENSITIVE : 0;
        item_actions[1].args = &commands[i];
        item_actions[1].arg_count = 1;

        kbl_item &item = items[i];
        item.key = str_from(c.name);
        item.title = str_from(c.name);
        item.subtitle = str_from(c.subtitle);
        item.image = str_from(s.image);
        item.image_kind = s.image_kind;
        item.actions = item_actions;
        item.action_count = CONNECTION_ACTIONS;
    }

    s.host->push_items(s.instance, generation, items.data(), static_cast<u32>(items.size()));
}

u32 freerdp_invoke(void *, kbl_str, kbl_str) {
    return KBL_INVOKE_HIDE;
}

constexpr kbl_plugin FREERDP_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("freerdp");
    plugin.name = str_from("FreeRDP");
    plugin.description = str_from("Launch preconfigured FreeRDP connections");
    plugin.create = freerdp_create;
    plugin.destroy = freerdp_destroy;
    plugin.query = freerdp_query;
    plugin.invoke = freerdp_invoke;
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &FREERDP_PLUGIN;
}
