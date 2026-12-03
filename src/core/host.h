#pragma once

#include "core/config.h"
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
// only; the host's sections and diagnostics already hold the new state
class HostSink {
public:
    virtual ~HostSink() = default;

    // a section that rendered something was cleared, for a new generation or for none
    virtual void section_reset(u32 instance) = 0;

    // the current generation of a section changed incrementally
    virtual void section_changed(u32 instance, const section_change &change) = 0;

    virtual void host_diagnostics_changed() = 0;

    // the selected position changed, including to or from none
    virtual void selection_changed() = 0;
};

// an in-process source for "builtin.<id>"; the descriptor is static
struct host_builtin final {
    std::string_view id;
    const kbl_plugin *plugin = nullptr;
};

struct host_params final {
    host_paths paths;
    config cfg; // validated
    // non-empty for an invalid configuration: no instance starts and these become the host
    // diagnostics
    std::vector<std::string> config_errors;
    std::vector<host_builtin> builtins;
    HostSink *sink = nullptr; // required; outlives the host
};

struct host;

struct host_destroy final {
    // destroys every instance, blocking on each plugin's destroy, and removes temporary private
    // directories
    void operator()(host *h) const;
};

using host_ptr = std::unique_ptr<host, host_destroy>;

// loads and starts every configured instance; a failing one becomes a host diagnostic. nullptr
// with error only when the wake descriptor can't be created
host_ptr host_create(host_params params, std::string *error);

// polls readable while worker updates wait for host_on_wake
int host_wake_fd(const host *h);

// drains every instance into its section and reports the changes to the sink
void host_on_wake(host *h);

// starts a new generation when query differs from the current one: a selected instance gets
// it with a query call, every other instance's section is cleared
void host_set_query(host *h, std::string_view query);

// instances in configuration order, including disabled ones
u32 host_instance_count(const host *h);
std::string_view host_instance_name(const host *h, u32 instance);
std::string_view host_instance_title(const host *h, u32 instance);
const section &host_section(const host *h, u32 instance);

std::span<const std::string> host_diagnostics(const host *h);

const selection &host_selection(const host *h);

// keyboard navigation with columns cells per grid row; false when the key doesn't apply to the
// selection (see selection_navigate)
bool host_navigate(host *h, selection_move move, u32 columns);

// a pointer selection; false for an item that doesn't exist
bool host_select(host *h, u32 instance, u32 item);
