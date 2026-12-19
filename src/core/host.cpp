#include "core/host.h"

#include "core/catalog.h"
#include "core/config.h"
#include "core/diagnostics.h"
#include "core/env.h"
#include "core/i18n.h"
#include "core/instance.h"
#include "core/log.h"
#include "core/plugin_loader.h"
#include "core/privileged.h"
#include "core/secret.h"
#include "core/spawn.h"
#include "core/trigger.h"
#include "core/wake.h"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <atomic>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct host_instance final {
    std::string name;
    std::string title;
    std::vector<trigger> triggers;
    const privileged_plugin *privileged = nullptr; // set once it accepted the plugin value
    privileged_texts texts;                        // of privileged
    plugin_module module;      // empty for privileged plugins, declared before instance, which it outlives
    std::string temporary_dir; // removed after destroy, empty for a persistent directory
    instance_ptr instance;     // null once disabled
    section results;
    u64 visible_generation = 0; // of visible_keys
    std::vector<std::string> visible_keys;
};

struct host_prompt_state final {
    u32 instance = 0;
    std::string action_id;
    std::string item_key;
    std::string text;
    SecretBuffer input; // KBL_MAX_STR_LEN bytes, allocated once: edits never leave copies behind
};

} // namespace

struct host final {
    HostSink *sink = nullptr;
    // paths.temporary_root is the only tree the host removes anything from
    // paths.home is the working directory of spawned processes without a cwd
    host_paths paths;
    std::vector<const privileged_plugin *> privileged;
    std::vector<host_static_plugin> static_plugins;
    config cfg; // of the running instances
    std::vector<std::string> detected_languages;
    std::vector<std::string> languages; // resolved from cfg and detected_languages
    std::vector<std::string> child_environment;
    wake_ptr wake;
    std::atomic<bool> pending{false};
    ipc_server_ptr ipc;         // null without serve_ipc
    bool reply_pending = false; // a reload's reply waits for awaiting_create to reach 0
    u32 awaiting_create = 0;    // started instances whose create outcome wasn't drained yet
    bool shown = false;
    u64 last_generation = 0;
    std::string query;
    Catalog catalog; // read by privileged plugins, declared before the instances that use it
    std::vector<host_instance> instances;
    std::vector<const section *> sections; // into instances, which never grows between reloads
    std::vector<std::string> diagnostics;
    selection selected;
    std::optional<host_prompt_state> prompt;
};

namespace {

// called by workers and plugin threads. signals once per batch of pending updates
void notify_host(void *context) {
    host *h = static_cast<host *>(context);
    if (!h->pending.exchange(true, std::memory_order_acq_rel)) {
        wake_signal(h->wake.get());
    }
}

// privileged claims come first, then static plugins, then plugin_paths. a static plugin's module
// gets the descriptor and its info, without a library
bool resolve_plugin(const host *h, const config_instance &source, host_instance *out, std::string *error) {
    const std::string_view name = source.plugin;
    if (const privileged_plugin *privileged = privileged_find(h->privileged, name); privileged != nullptr) {
        // host_params.cfg is trusted to be validated, but an empty rest never reaches accept
        if (!privileged_check_rest(name, error) || !privileged->accept(name, &out->texts, error)) {
            return false;
        }
        out->privileged = privileged;
        return true;
    }

    for (const host_static_plugin &plugin : h->static_plugins) {
        if (plugin.name == name) {
            if (!plugin_read_descriptor(plugin.plugin, &out->module.info, error)) {
                return false;
            }
            out->module.descriptor = plugin.plugin;
            return true;
        }
    }
    return plugin_load(h->cfg.plugin_paths, name, &out->module, error);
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
    if (!paths_remove_tree(h->paths.temporary_root, hi->temporary_dir, &error)) {
        log_write(hi->name, error);
    }
    hi->temporary_dir.clear();
}

// the translation namespace of an instance's texts, empty without a valid descriptor or an
// accepting privileged plugin
const std::string &instance_domain(const host_instance &hi) {
    return hi.privileged != nullptr ? hi.texts.domain : hi.module.info.id;
}

// false with error when the instance stays disabled
bool load_instance(host *h, const config_instance &source, host_instance *out, std::string *error) {
    for (std::size_t i = 0; i < source.triggers.size(); ++i) {
        trigger compiled;
        trigger_error trigger_failure;
        if (!trigger_compile(source.triggers[i], &compiled, &trigger_failure)) {
            *error = fmt::format("triggers[{}]: {}", i, trigger_failure.message);
            return false;
        }
        out->triggers.push_back(std::move(compiled));
    }

    if (!resolve_plugin(h, source, out, error)) {
        return false;
    }

    std::string dir;
    bool temporary = false;
    if (!prepare_private_dir(h->paths, source, &dir, &temporary, error)) {
        return false;
    }
    if (temporary) {
        out->temporary_dir = dir;
    }

    instance_params start;
    start.name = source.name;
    start.plugin = out->module.descriptor;
    start.privileged = out->privileged;
    if (out->privileged != nullptr) {
        start.source = source;
    }
    start.domain = instance_domain(*out);
    start.settings = source.settings;
    start.languages = h->languages;
    start.item_cap = config_item_cap(h->cfg, source);
    start.show_highlights = source.show_highlights;
    start.private_dir = std::move(dir);
    start.config_dir = h->paths.config_dir;
    start.home = h->paths.home;
    start.notify.fn = notify_host;
    start.notify.context = h;
    start.catalog = out->privileged != nullptr ? &h->catalog : nullptr;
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

// starts every instance of h->cfg in configured order. the load failures replace the host
// diagnostics and the catalog
void load_instances(host *h) {
    h->languages = i18n_resolve_languages(h->cfg.language, h->detected_languages);
    log_print(
        "", "languages: {} ({})", h->languages.empty() ? "none" : fmt::format("{}", fmt::join(h->languages, ", ")),
        h->cfg.language.empty() ? "auto" : "configured");
    std::vector<std::string> failures;
    std::vector<catalog_entry> entries;
    h->instances.reserve(h->cfg.instances.size());
    entries.reserve(h->cfg.instances.size());
    for (const config_instance &source : h->cfg.instances) {
        host_instance &hi = h->instances.emplace_back();
        hi.name = source.name;
        hi.title = source.title;

        std::string failure;
        const bool loaded = load_instance(h, source, &hi, &failure);

        catalog_entry &entry = entries.emplace_back();
        entry.name = source.name;
        entry.title = source.title;
        const std::string &plugin_name = hi.privileged != nullptr ? hi.texts.name : hi.module.info.name;
        entry.plugin = plugin_name.empty() ? source.plugin : plugin_name;
        entry.plugin_value = source.plugin;
        entry.description = hi.privileged != nullptr ? hi.texts.description : hi.module.info.description;
        entry.domain = instance_domain(hi);
        entry.triggers = source.triggers;

        if (loaded) {
            ++h->awaiting_create;
        } else {
            hi.module = plugin_module{};
            failures.push_back(instance_failure(source.name, failure));
            entry.failure = std::move(failure);
        }
    }
    h->catalog.replace(std::move(entries));
    diagnostics_replace(&h->diagnostics, std::move(failures));

    h->sections.reserve(h->instances.size());
    for (const host_instance &hi : h->instances) {
        h->sections.push_back(&hi.results);
    }
}

// destroys every instance, blocking on each plugin's destroy, then unloads the libraries
void unload_instances(host *h) {
    for (host_instance &hi : h->instances) {
        hi.instance.reset();
        remove_temporary_dir(h, &hi);
    }
    h->sections.clear();
    h->instances.clear();
    h->awaiting_create = 0;
}

// leaves prompt mode and hands its state over, the input wiped when the caller drops it. the
// input shows the hidden query again
std::optional<host_prompt_state> end_prompt(host *h) {
    if (!h->prompt.has_value()) {
        return std::nullopt;
    }
    std::optional<host_prompt_state> state = std::move(h->prompt);
    h->prompt.reset();
    h->sink->prompt_changed();
    h->sink->query_replaced(h->query);
    return state;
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
    if (h->prompt.has_value() && h->prompt->instance == index) {
        end_prompt(h);
    }
    host_instance &hi = h->instances[index];
    hi.instance.reset();
    hi.module = plugin_module{};
    remove_temporary_dir(h, &hi);
    reset_section(h, index, 0);
    h->catalog.set_failure(index, reason);
    diagnostics_add(&h->diagnostics, instance_failure(hi.name, reason));
    h->sink->host_diagnostics_changed();
}

void report_selection(host *h, const selection &before) {
    if (!selection_same_position(before, h->selected)) {
        h->sink->selection_changed();
    }
}

// a selected instance gets h->query with a query call, every other instance's section is cleared
void start_generation(host *h) {
    const u64 generation = ++h->last_generation;
    for (u32 i = 0; i < h->instances.size(); ++i) {
        host_instance &hi = h->instances[i];
        if (hi.instance == nullptr) {
            continue;
        }

        trigger_hit hit;
        if (trigger_select(hi.triggers, h->query, &hit)) {
            instance_query(hi.instance.get(), generation, h->query, hit);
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

// a shown window starts with an empty query. clearing it on hide also stops the plugins from
// working for a hidden window. shown is set before the sink call, which makes the UI's report of
// that change a no-op
void set_shown(host *h, bool shown, window_origin origin) {
    if (h->shown == shown) {
        return;
    }
    end_prompt(h);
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

void start_process(
    const host *h, std::string_view instance, std::span<const std::string> argv, const std::string &cwd) {
    std::string error;
    if (!spawn_detached(argv, cwd, h->child_environment, &error)) {
        log_write(instance, error);
    }
}

void enter_prompt(host *h, u32 index, const result_action &action, std::string_view item_key) {
    host_prompt_state state;
    if (!state.input.allocate(KBL_MAX_STR_LEN)) {
        log_write(h->instances[index].name, "cannot open the prompt: out of memory");
        return;
    }
    state.instance = index;
    state.action_id = action.args[0];
    state.item_key.assign(item_key);
    state.text = action.args[1];
    h->prompt = std::move(state);
    h->sink->prompt_changed();
}

// true when the action's kind hides the window, which is left to the caller. action is a copy:
// hiding and replacing the query clear the section it came from. item_key is empty for a
// follow-up, which is never an invoke or a prompt
bool run_action(host *h, u32 index, const result_action &action, std::string_view item_key) {
    // validation guarantees a payload, an action without one does nothing
    if (action.args.empty()) {
        return false;
    }

    host_instance &hi = h->instances[index];
    switch (action.kind) {
        case action_kind::spawn:
            start_process(h, hi.name, action.args, action.cwd.empty() ? h->paths.home : action.cwd);
            return true;
        case action_kind::open:
            start_process(h, hi.name, spawn_open_argv(action.args[0]), h->paths.home);
            return true;
        case action_kind::copy:
            h->sink->clipboard_copy(action.args[0], action.sensitive, h->cfg.sensitive_clear_seconds);
            return true;
        case action_kind::set_query:
            // reported even when unchanged, which still puts the cursor at the end
            host_set_query(h, action.args[0]);
            h->sink->query_replaced(action.args[0]);
            break;
        case action_kind::invoke:
            if (hi.instance != nullptr && !item_key.empty()) {
                instance_invoke(hi.instance.get(), action.args[0], std::string{item_key});
            }
            break;
        case action_kind::prompt:
            if (hi.instance != nullptr && !item_key.empty() && action.args.size() == 2) {
                enter_prompt(h, index, action, item_key);
            }
            break;
        default:
            break;
    }
    return false;
}

struct finished_invoke final {
    u32 instance = 0;
    invoke_result result;
};

// false for an invalid configuration file, whose errors replace the host diagnostics while the
// running instances stay as they are
bool reload(host *h) {
    config cfg;
    std::vector<std::string> errors;
    if (!config_load(h->paths.config_file, h->paths.home, h->privileged, &cfg, &errors)) {
        diagnostics_replace(&h->diagnostics, std::move(errors));
        h->sink->host_diagnostics_changed();
        return false;
    }

    end_prompt(h);
    const selection before = h->selected;
    unload_instances(h);
    selection_reset(&h->selected);
    h->cfg = std::move(cfg);
    load_instances(h);
    h->sink->instances_replaced();
    h->sink->host_diagnostics_changed();
    report_selection(h, before);
    if (!h->query.empty()) {
        start_generation(h);
    }
    return true;
}

// a reload's reply carries the failures of creates too, which arrive through the drains
void reply_when_loaded(host *h) {
    if (h->reply_pending && h->awaiting_create == 0) {
        h->reply_pending = false;
        ipc_server_reply(h->ipc.get(), h->diagnostics);
    }
}

// reopens the section's generation the invoke canceled and appends the diagnostics the invoke
// reported. images delivered meanwhile were dropped, and repeating the visibility hint lets the
// plugin deliver them again
void resume_generation(host *h, u32 index, std::vector<std::string> diagnostics) {
    host_instance &hi = h->instances[index];
    const u64 generation = hi.results.generation;
    if (hi.instance == nullptr || !instance_resume(hi.instance.get(), generation)) {
        return;
    }
    section_updates updates;
    updates.generation = generation;
    updates.diagnostics = std::move(diagnostics);
    section_change change;
    if (results_apply(&hi.results, &updates, &change)) {
        h->sink->section_changed(index, change);
    }
    if (hi.visible_generation == generation && !hi.visible_keys.empty()) {
        instance_visible(hi.instance.get(), generation, hi.visible_keys);
    }
}

// false once the instance list is gone or going, which voids the remaining finished invokes
bool finish_invoke(host *h, finished_invoke *finished) {
    invoke_result &result = finished->result;
    switch (result.request) {
        case host_request::quit:
            h->sink->quit_requested();
            return false;
        case host_request::reload:
            set_shown(h, false, WINDOW_BY_HOST);
            reload(h);
            return false;
        case host_request::none:
        default:
            break;
    }

    // the disposition stands in for the hide of a follow-up kind that hides. the only other valid
    // kind is set_query, whose new generation leaves nothing to dispose of
    if (result.follow_up.has_value() && !run_action(h, finished->instance, *result.follow_up, {})) {
        return true;
    }
    switch (result.disposition) {
        case invoke_disposition::keep_shown:
            start_generation(h);
            break;
        case invoke_disposition::keep_results:
            resume_generation(h, finished->instance, std::move(result.diagnostics));
            break;
        case invoke_disposition::hide:
        default:
            set_shown(h, false, WINDOW_BY_HOST);
            break;
    }
    return true;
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
            if (reload(h)) {
                h->reply_pending = true;
                reply_when_loaded(h);
                return;
            }
            diagnostics.assign(h->diagnostics.begin(), h->diagnostics.end());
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
    unload_instances(h);
    delete h;
}

host_ptr host_create(host_params params, std::string *error) {
    // every member has a default initializer
    host_ptr h{new (std::nothrow) host};
    if (h == nullptr) {
        *error = "out of memory";
        return nullptr;
    }

    h->sink = params.sink;
    h->paths = std::move(params.paths);
    h->privileged = std::move(params.privileged);
    h->static_plugins = std::move(params.static_plugins);
    h->detected_languages = std::move(params.detected_languages);
    h->child_environment = env_child_environment(params.env);
    h->wake = wake_open(error);
    if (h->wake == nullptr) {
        return nullptr;
    }
    if (params.serve_ipc) {
        h->ipc = ipc_server_start(h->paths.socket_file, wake_notify{notify_host, h.get()}, error);
        if (h->ipc == nullptr) {
            return nullptr;
        }
    }

    // a degraded start: no instance runs until a reload succeeds
    if (!params.config_errors.empty()) {
        diagnostics_replace(&h->diagnostics, std::move(params.config_errors));
        return h;
    }

    h->cfg = std::move(params.cfg);
    load_instances(h.get());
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
    // completed after draining, since they can start a generation or hide, clearing sections
    std::vector<finished_invoke> invokes;
    for (u32 i = 0; i < h->instances.size(); ++i) {
        host_instance &hi = h->instances[i];
        instance_updates updates;
        if (hi.instance == nullptr || !instance_drain(hi.instance.get(), &updates)) {
            continue;
        }

        if (updates.created.has_value()) {
            if (h->awaiting_create > 0) {
                --h->awaiting_create;
            }
            if (!*updates.created) {
                disable_instance(h, i, "create failed");
                continue;
            }
        }

        // updates of a superseded generation are dropped here
        section_change change;
        if (results_apply(&hi.results, &updates.section, &change)) {
            h->sink->section_changed(i, change);
        }
        for (invoke_result &result : updates.invokes) {
            invokes.push_back(finished_invoke{i, std::move(result)});
        }
    }

    selection_update(&h->selected, h->sections);
    report_selection(h, before);
    reply_when_loaded(h);

    for (finished_invoke &finished : invokes) {
        if (!finish_invoke(h, &finished)) {
            break;
        }
    }
}

void host_set_query(host *h, std::string_view query) {
    if (h->prompt.has_value() || query == h->query) {
        return;
    }
    h->query.assign(query);
    start_generation(h);
}

std::string_view host_query(const host *h) {
    return h->query;
}

bool host_shown(const host *h) {
    return h->shown;
}

const config &host_config(const host *h) {
    return h->cfg;
}

void host_window_visible(host *h, bool visible) {
    set_shown(h, visible, WINDOW_BY_UI);
}

void host_visible(host *h, u32 instance, std::span<const u32> items) {
    if (instance >= h->instances.size()) {
        return;
    }
    host_instance &hi = h->instances[instance];
    const u64 generation = hi.results.generation;
    if (hi.instance == nullptr || generation == 0) {
        return;
    }

    std::vector<std::string> keys;
    keys.reserve(items.size());
    for (const u32 item : items) {
        if (item < hi.results.items.size()) {
            keys.push_back(hi.results.items[item].key);
        }
    }

    // a new generation starts with nothing sent, which also leaves an empty set unsent
    if (hi.visible_generation != generation) {
        hi.visible_generation = generation;
        hi.visible_keys.clear();
    }
    if (keys == hi.visible_keys) {
        return;
    }
    hi.visible_keys = keys;
    instance_visible(hi.instance.get(), generation, std::move(keys));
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

const result_item *host_selected_item(const host *h) {
    const selection &s = h->selected;
    if (!s.active || s.instance >= h->instances.size()) {
        return nullptr;
    }
    const section &results = h->instances[s.instance].results;
    return s.item < results.items.size() ? &results.items[s.item] : nullptr;
}

bool host_complete(host *h) {
    const result_item *item = h->prompt.has_value() ? nullptr : host_selected_item(h);
    if (item == nullptr || item->completion.empty()) {
        return false;
    }
    // a copy: the new generation clears the section that holds it
    const std::string completion = item->completion;
    // Tab on the current query re-runs it, which lets a plugin offer a new draw
    if (completion == h->query) {
        start_generation(h);
    } else {
        host_set_query(h, completion);
    }
    h->sink->query_replaced(completion);
    return true;
}

bool host_activate(host *h, u32 action) {
    const result_item *found = h->prompt.has_value() ? nullptr : host_selected_item(h);
    if (found == nullptr || action >= found->actions.size()) {
        return false;
    }

    const selection &s = h->selected;
    const result_item &item = *found;
    const result_action chosen = item.actions[action];
    const std::string key = item.key;
    if (run_action(h, s.instance, chosen, key)) {
        set_shown(h, false, WINDOW_BY_HOST);
    }
    return true;
}

bool host_prompt(const host *h, u32 *instance, std::string_view *text) {
    if (!h->prompt.has_value()) {
        return false;
    }
    *instance = h->prompt->instance;
    *text = h->prompt->text;
    return true;
}

void host_prompt_input(host *h, std::string_view text) {
    // the buffer's capacity is the limit, a longer text leaves the input as it was
    if (h->prompt.has_value()) {
        h->prompt->input.assign(text);
    }
}

bool host_prompt_submit(host *h) {
    std::optional<host_prompt_state> state = end_prompt(h);
    if (!state.has_value()) {
        return false;
    }
    if (state->instance < h->instances.size()) {
        host_instance &hi = h->instances[state->instance];
        if (hi.instance != nullptr) {
            instance_submit(
                hi.instance.get(), std::move(state->action_id), std::move(state->item_key), std::move(state->input));
        }
    }
    return true;
}

bool host_prompt_cancel(host *h) {
    return end_prompt(h).has_value();
}
