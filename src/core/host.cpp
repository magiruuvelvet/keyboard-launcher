#include "core/host.h"

#include "core/diagnostics.h"
#include "core/instance.h"
#include "core/log.h"
#include "core/plugin_loader.h"
#include "core/trigger.h"
#include "core/wake.h"

#include <fmt/format.h>

#include <atomic>
#include <new>
#include <utility>

namespace {

struct host_instance final {
    std::string name;
    std::string title;
    std::vector<trigger> triggers;
    plugin_module module;      // empty for builtins; declared before instance, which it outlives
    std::string temporary_dir; // removed after destroy; empty for a persistent directory
    instance_ptr instance;     // null once disabled
    section results;
};

} // namespace

struct host final {
    HostSink *sink = nullptr;
    std::string temporary_root; // the only tree the host removes anything from
    wake_ptr wake;
    std::atomic<bool> pending{false};
    ipc_server_ptr ipc; // null without serve_ipc
    bool shown = false;
    u64 last_generation = 0;
    std::string query;
    std::vector<host_instance> instances;
    std::vector<const section *> sections; // into instances, which never grows after host_create
    std::vector<std::string> diagnostics;
    selection selected;
};

namespace {

// called by workers and plugin threads; signals once per batch of pending updates
void notify_host(void *context) {
    host *h = static_cast<host *>(context);
    if (!h->pending.exchange(true, std::memory_order_acq_rel)) {
        wake_signal(h->wake.get());
    }
}

bool resolve_plugin(
    const host_params &params, const config_instance &source, plugin_module *module, const kbl_plugin **out,
    std::string *error) {
    const std::string_view name = source.plugin;
    if (!name.starts_with(CONFIG_BUILTIN_PREFIX)) {
        if (!plugin_load(params.cfg.plugin_paths, name, module, error)) {
            return false;
        }
        *out = module->descriptor;
        return true;
    }

    const std::string_view id = name.substr(CONFIG_BUILTIN_PREFIX.size());
    for (const host_builtin &builtin : params.builtins) {
        if (builtin.id == id) {
            plugin_info info;
            if (!plugin_read_descriptor(builtin.plugin, &info, error)) {
                return false;
            }
            *out = builtin.plugin;
            return true;
        }
    }
    *error = fmt::format("unknown builtin '{}'", id);
    return false;
}

bool prepare_private_dir(
    const host_paths &paths, const config_instance &source, std::string *dir, bool *temporary, std::string *error) {
    *temporary = source.private_dir == private_dir_kind::temporary;
    if (!*temporary) {
        *dir = paths_persistent_dir(paths, source.name);
        return paths_make_dirs(*dir, error);
    }

    *dir = paths_temporary_dir(paths, source.name);
    return paths_prepare_private_root(paths.temporary_root, error) &&
           paths_make_dirs(paths.instances_dir, error) &&
           paths_remove_tree(paths.temporary_root, *dir, error) &&
           paths_make_dirs(*dir, error);
}

void remove_temporary_dir(const host *h, host_instance *hi) {
    if (hi->temporary_dir.empty()) {
        return;
    }
    std::string error;
    if (!paths_remove_tree(h->temporary_root, hi->temporary_dir, &error)) {
        log_write(hi->name, error);
    }
    hi->temporary_dir.clear();
}

// false with error when the instance stays disabled
bool load_instance(
    host *h, const host_params &params, const config_instance &source, host_instance *out, std::string *error) {
    for (std::size_t i = 0; i < source.triggers.size(); ++i) {
        trigger compiled;
        trigger_error trigger_failure;
        if (!trigger_compile(source.triggers[i], &compiled, &trigger_failure)) {
            *error = fmt::format("triggers[{}]: {}", i, trigger_failure.message);
            return false;
        }
        out->triggers.push_back(std::move(compiled));
    }

    const kbl_plugin *plugin = nullptr;
    if (!resolve_plugin(params, source, &out->module, &plugin, error)) {
        return false;
    }

    std::string dir;
    bool temporary = false;
    if (!prepare_private_dir(params.paths, source, &dir, &temporary, error)) {
        return false;
    }
    if (temporary) {
        out->temporary_dir = dir;
    }

    instance_params start;
    start.name = source.name;
    start.plugin = plugin;
    start.settings = source.settings;
    start.item_cap = config_item_cap(params.cfg, source);
    start.private_dir = std::move(dir);
    start.config_dir = params.paths.config_dir;
    start.notify.fn = notify_host;
    start.notify.context = h;
    out->instance = instance_start(std::move(start));
    if (out->instance == nullptr) {
        *error = "out of memory";
        remove_temporary_dir(h, out);
        return false;
    }
    return true;
}

std::string instance_failure(std::string_view name, std::string_view error) {
    return fmt::format("instance {}: {}", name, error);
}

void reset_section(host *h, u32 index, u64 generation) {
    section &results = h->instances[index].results;
    const bool was_visible = !results_section_empty(results);
    results_reset(&results, generation);
    if (was_visible) {
        h->sink->section_reset(index);
    }
}

void disable_instance(host *h, u32 index, std::string_view reason) {
    host_instance &hi = h->instances[index];
    hi.instance.reset();
    hi.module = plugin_module{};
    remove_temporary_dir(h, &hi);
    reset_section(h, index, 0);
    diagnostics_add(&h->diagnostics, instance_failure(hi.name, reason));
    h->sink->host_diagnostics_changed();
}

void report_selection(host *h, const selection &before) {
    if (!selection_same_position(before, h->selected)) {
        h->sink->selection_changed();
    }
}

void clear_query(host *h) {
    if (h->query.empty()) {
        return;
    }
    host_set_query(h, "");
    h->sink->query_replaced("");
}

enum window_origin {
    WINDOW_BY_HOST, // the UI still has to show or hide the window
    WINDOW_BY_UI,   // the window already changed
};

// a shown window starts with an empty query; clearing it on hide also stops the plugins from
// working for a hidden window. shown is set before the sink call, which makes the UI's report of
// that change a no-op
void set_shown(host *h, bool shown, window_origin origin) {
    if (h->shown == shown) {
        return;
    }
    h->shown = shown;
    if (shown) {
        clear_query(h);
    }
    if (origin == WINDOW_BY_HOST) {
        if (shown) {
            h->sink->window_show();
        } else {
            h->sink->window_hide();
        }
    }
    if (!shown) {
        clear_query(h);
    }
}

void run_command(host *h, ipc_command command) {
    std::vector<std::string> diagnostics;
    bool quit = false;
    switch (command) {
        case ipc_command::toggle:
            set_shown(h, !h->shown, WINDOW_BY_HOST);
            break;
        case ipc_command::show:
            set_shown(h, true, WINDOW_BY_HOST);
            break;
        case ipc_command::hide:
            set_shown(h, false, WINDOW_BY_HOST);
            break;
        case ipc_command::reload:
            diagnostics.emplace_back("reload is not implemented");
            break;
        case ipc_command::quit:
            quit = true;
            break;
        default:
            diagnostics.emplace_back("unknown command");
            break;
    }

    // the reply goes out before teardown, which can block on plugins
    ipc_server_reply(h->ipc.get(), diagnostics);
    if (quit) {
        h->sink->quit_requested();
    }
}

} // namespace

void host_destroy::operator()(host *h) const {
    h->ipc.reset();
    for (host_instance &hi : h->instances) {
        hi.instance.reset();
        remove_temporary_dir(h, &hi);
    }
    delete h;
}

host_ptr host_create(host_params params, std::string *error) {
    host_ptr h{new (std::nothrow) host{}};
    if (h == nullptr) {
        *error = "out of memory";
        return nullptr;
    }

    h->sink = params.sink;
    h->temporary_root = params.paths.temporary_root;
    h->wake = wake_open(error);
    if (h->wake == nullptr) {
        return nullptr;
    }
    if (params.serve_ipc) {
        h->ipc = ipc_server_start(params.paths.socket_file, wake_notify{notify_host, h.get()}, error);
        if (h->ipc == nullptr) {
            return nullptr;
        }
    }

    if (!params.config_errors.empty()) {
        diagnostics_replace(&h->diagnostics, std::move(params.config_errors));
        return h;
    }

    std::vector<std::string> failures;
    h->instances.reserve(params.cfg.instances.size());
    for (const config_instance &source : params.cfg.instances) {
        host_instance &hi = h->instances.emplace_back();
        hi.name = source.name;
        hi.title = source.title;

        std::string failure;
        if (!load_instance(h.get(), params, source, &hi, &failure)) {
            hi.module = plugin_module{};
            failures.push_back(instance_failure(source.name, failure));
        }
    }
    diagnostics_replace(&h->diagnostics, std::move(failures));

    h->sections.reserve(h->instances.size());
    for (const host_instance &hi : h->instances) {
        h->sections.push_back(&hi.results);
    }
    return h;
}

int host_wake_fd(const host *h) {
    return wake_fd(h->wake.get());
}

void host_on_wake(host *h) {
    // cleared before draining: an update staged from here on signals again
    wake_clear(h->wake.get());
    h->pending.store(false, std::memory_order_release);

    ipc_command command = ipc_command::toggle;
    if (h->ipc != nullptr && ipc_server_take(h->ipc.get(), &command)) {
        run_command(h, command);
    }

    const selection before = h->selected;
    for (u32 i = 0; i < h->instances.size(); ++i) {
        host_instance &hi = h->instances[i];
        instance_updates updates;
        if (hi.instance == nullptr || !instance_drain(hi.instance.get(), &updates)) {
            continue;
        }

        if (updates.created.has_value() && !*updates.created) {
            disable_instance(h, i, "create failed");
            continue;
        }

        // updates of a superseded generation are dropped here
        section_change change;
        if (results_apply(&hi.results, &updates.section, &change)) {
            h->sink->section_changed(i, change);
        }
    }

    selection_update(&h->selected, h->sections);
    report_selection(h, before);
}

void host_set_query(host *h, std::string_view query) {
    if (query == h->query) {
        return;
    }
    h->query.assign(query);
    const u64 generation = ++h->last_generation;

    for (u32 i = 0; i < h->instances.size(); ++i) {
        host_instance &hi = h->instances[i];
        if (hi.instance == nullptr) {
            continue;
        }

        trigger_hit hit;
        if (trigger_select(hi.triggers, query, &hit)) {
            instance_query(hi.instance.get(), generation, query, hit);
            reset_section(h, i, generation);
        } else if (hi.results.generation != 0) {
            instance_cancel(hi.instance.get());
            reset_section(h, i, 0);
        }
    }

    const selection before = h->selected;
    selection_reset(&h->selected);
    selection_update(&h->selected, h->sections);
    report_selection(h, before);
}

bool host_shown(const host *h) {
    return h->shown;
}

void host_window_visible(host *h, bool visible) {
    set_shown(h, visible, WINDOW_BY_UI);
}

u32 host_instance_count(const host *h) {
    return static_cast<u32>(h->instances.size());
}

std::string_view host_instance_name(const host *h, u32 instance) {
    return h->instances[instance].name;
}

std::string_view host_instance_title(const host *h, u32 instance) {
    return h->instances[instance].title;
}

const section &host_section(const host *h, u32 instance) {
    return h->instances[instance].results;
}

std::span<const std::string> host_diagnostics(const host *h) {
    return h->diagnostics;
}

const selection &host_selection(const host *h) {
    return h->selected;
}

bool host_navigate(host *h, selection_move move, u32 columns) {
    const selection before = h->selected;
    const bool applied = selection_navigate(&h->selected, h->sections, move, columns);
    report_selection(h, before);
    return applied;
}

bool host_select(host *h, u32 instance, u32 item) {
    const selection before = h->selected;
    const bool selected = selection_select(&h->selected, h->sections, instance, item);
    report_selection(h, before);
    return selected;
}
