#pragma once

#include "core/config.h"
#include "core/env.h"
#include "core/ipc.h"
#include "core/paths.h"
#include "core/plugin_abi.h"
#include "core/results.h"
#include "core/selection.h"
#include "core/types.h"

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// display side of the host, implemented by the UI. called on the main thread from host calls
// only. the host's sections and diagnostics already hold the new state
class HostSink {
public:
    virtual ~HostSink() = default;

    // a section that rendered something was cleared, for a new generation or for none
    virtual void section_reset(u32 instance) = 0;

    // the current generation of a section changed incrementally
    virtual void section_changed(u32 instance, const section_change &change) = 0;

    // a reload replaced every instance. all sections start empty and the count may differ
    virtual void instances_replaced() = 0;

    virtual void host_diagnostics_changed() = 0;

    // the selected position changed, including to or from none
    virtual void selection_changed() = 0;

    // the window's visibility as the host tracks it. showing also takes keyboard focus
    virtual void window_show() = 0;
    virtual void window_hide() = 0;

    // the host replaced the query. the input takes the text over, which makes the host_set_query
    // that may follow a no-op. leaving prompt mode reports the query it hid
    virtual void query_replaced(std::string_view query) = 0;

    // prompt mode began or ended (see host_prompt). on entry the input clears itself, masks what is
    // typed and reports edits through host_prompt_input
    virtual void prompt_changed() = 0;

    // places text on the clipboard. a sensitive copy is marked for clipboard managers and given
    // up after clear_seconds if the selection still holds it
    virtual void clipboard_copy(std::string_view text, bool sensitive, u32 clear_seconds) = 0;

    // quit was acknowledged, the UI ends its event loop and then destroys the host
    virtual void quit_requested() = 0;
};

// a plugin descriptor linked into the binary, loaded under a base name without a library. the
// descriptor is static
struct host_static_plugin final {
    std::string_view name;
    const kbl_plugin *plugin = nullptr;
};

struct host_params final {
    host_paths paths; // a reload reads paths.config_file
    config cfg;       // validated against privileged
    // non-empty for an invalid configuration: no instance starts and these become the host
    // diagnostics, until a reload succeeds
    std::vector<std::string> config_errors;
    // a plugin value resolves to the privileged plugin covering it, else to a static plugin of
    // its name, else to a library in plugin_paths
    std::vector<const privileged_plugin *> privileged;
    std::vector<host_static_plugin> static_plugins;
    // the preferred languages the GUI toolkit derives from the session, as it reports them. the
    // configured language replaces them
    std::vector<std::string> detected_languages;
    // the variables the host overrode on itself, restored for spawned processes
    env_snapshot env;
    HostSink *sink = nullptr; // required, outlives the host
    // serves commands on paths.socket_file, which needs the singleton lock held
    bool serve_ipc = false;
};

struct host;

struct host_destroy final {
    // stops the IPC server, which answers a waiting command with an error, destroys every
    // instance, blocking on each plugin's destroy, and removes temporary private directories
    void operator()(host *h) const;
};

using host_ptr = std::unique_ptr<host, host_destroy>;

// loads and starts every configured instance. a failing one becomes a host diagnostic. nullptr
// with error only when the wake descriptor or the IPC server can't be set up
host_ptr host_create(host_params params, std::string *error);

// polls readable while worker updates or an IPC command wait for host_on_wake
int host_wake_fd(const host *h);

// runs a waiting IPC command, drains every instance into its section and reports the changes to
// the sink, then completes finished invokes: a privileged plugin's quit or reload request runs like the IPC
// command, a follow-up action runs as if activated, otherwise keep shown re-runs the current query
// as a new generation, keep results resumes the generation the invoke canceled, leaving the
// section and the selection as they are, and anything else hides the window.
//
// reload loads the configuration file again. an invalid one only replaces the host diagnostics.
// a valid one destroys every instance, unloads the libraries, starts the new set and re-runs a
// non-empty query. the IPC reply waits for every new instance's create outcome, without blocking,
// and carries the load failures. no further command is taken meanwhile
void host_on_wake(host *h);

// whether the host considers the window shown. it starts hidden
bool host_shown(const host *h);

// the configuration in effect, replaced by a successful reload. the defaults after an invalid start
const config &host_config(const host *h);

// the UI's report of the window's actual visibility. a change the host didn't ask for, such as a
// window manager close, updates the shown state and the query like the show and hide commands,
// without asking the sink to show or hide again. reporting a change the host asked for is a no-op
void host_window_visible(host *h, bool visible);

// starts a new generation when query differs from the current one: a selected instance gets
// it with a query call, every other instance's section is cleared. ignored in prompt mode, which
// keeps prompt input from ever becoming the query
void host_set_query(host *h, std::string_view query);

// the query of the current generation, also while prompt mode hides it. valid until the next host
// call
std::string_view host_query(const host *h);

// the items of an instance's section that are shown or within the view's margin, as indices in
// display order. enqueues a visible call when their keys differ from the last set sent for the
// section's generation. indices past the section are ignored
void host_visible(host *h, u32 instance, std::span<const u32> items);

// instances in configuration order, including disabled ones
u32 host_instance_count(const host *h);
std::string_view host_instance_name(const host *h, u32 instance);
std::string_view host_instance_title(const host *h, u32 instance);
const section &host_section(const host *h, u32 instance);

std::span<const std::string> host_diagnostics(const host *h);

const selection &host_selection(const host *h);

// keyboard navigation with columns cells per grid row. false when the key doesn't apply to the
// selection (see selection_navigate)
bool host_navigate(host *h, selection_move move, u32 columns);

// a pointer selection. false for an item that doesn't exist
bool host_select(host *h, u32 instance, u32 item);

// the selected item, or nullptr. valid until the next host call
const result_item *host_selected_item(const host *h);

// applies the selected item's completion like a set_query action, and starts a new generation of
// an unchanged query. false when nothing is selected or the item has no completion
bool host_complete(host *h);

// runs action, 0 being the default, of the selected item: spawn, open and copy hide the window,
// set_query replaces the query, invoke leaves the window to the plugin's result and prompt enters
// prompt mode. false when nothing is selected, the item has no such action or a prompt is open
bool host_activate(host *h, u32 action);

// prompt mode: the query and its generation stay as they are behind one line of secret input for
// the instance that owns the prompt action. hiding the window, a reload and disabling the instance
// leave it without a submit. the host wipes its copy of the input whenever it ends

// false outside prompt mode. text is the action's prompt text, valid until the next host call
bool host_prompt(const host *h, u32 *instance, std::string_view *text);

// replaces the input. ignored outside prompt mode and for text above KBL_MAX_STR_LEN bytes, which
// keeps the previous input
void host_prompt_input(host *h, std::string_view text);

// leaves prompt mode and hands the input to the instance's submit like an invoke, which cancels
// its generation. false outside prompt mode
bool host_prompt_submit(host *h);

// leaves prompt mode without a submit. false outside prompt mode
bool host_prompt_cancel(host *h);
