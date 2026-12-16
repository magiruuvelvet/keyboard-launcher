#pragma once

#include "core/catalog.h"
#include "core/config.h"
#include "core/plugin_abi.h"
#include "core/results.h"
#include "core/secret.h"
#include "core/trigger.h"
#include "core/types.h"
#include "core/wake.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct instance_params final {
    std::string name;
    const kbl_plugin *plugin = nullptr; // checked by plugin_read_descriptor
    std::string domain;                 // translation namespace of the plugin's messages
    std::vector<config_setting> settings;
    std::vector<std::string> languages; // canonical tags, most preferred first
    u32 item_cap = 0;
    std::string private_dir;
    std::string config_dir;
    std::string home; // absolute, what expand_path puts in place of "~"
    // called from the worker or a plugin thread, without any instance lock held, whenever the
    // instance's updates go from drained to pending
    wake_notify notify;
    // set for builtins only, which read it through instance_catalog, outlives the instance
    const Catalog *catalog = nullptr;
};

// builtin asks the host from its invoke
enum class host_request {
    none,
    quit,
    reload,
};

enum class invoke_disposition {
    hide,
    keep_shown,   // re-runs the current query
    keep_results, // leaves the current generation alone
};

// a request replaces follow_up and the disposition. the disposition replaces the hide of a spawn,
// open or copy follow_up, and a set_query follow_up replaces the disposition
struct invoke_result final {
    invoke_disposition disposition = invoke_disposition::hide;
    std::optional<result_action> follow_up;
    host_request request = host_request::none;
    // reported during invoke for the generation it canceled, shown only on keep results
    std::vector<std::string> diagnostics;
};

// everything staged since the previous drain
struct instance_updates final {
    std::optional<bool> created; // the outcome of create, in the first drain after it
    std::vector<invoke_result> invokes;
    section_updates section;
};

// the plugin ABI's instance token is the host's whole instance state
struct instance_destroy final {
    // cancels the current generation, drops queued query and visible tasks, runs the plugin's
    // destroy as the last task and joins the worker. the one call that blocks the main thread on
    // a plugin
    void operator()(kbl_instance *instance) const;
};

using instance_ptr = std::unique_ptr<kbl_instance, instance_destroy>;

// starts the worker, whose first call is create. a failed create ends the worker without
// destroy, and every later task is discarded. nullptr when allocation fails
instance_ptr instance_start(instance_params params);

// builtins only, outside the plugin ABI. both take the instance token passed to create

// nullptr for an instance started without a catalog
const Catalog *instance_catalog(const kbl_instance *instance);

// worker thread during invoke only. a later call replaces an earlier one
void instance_request(kbl_instance *instance, host_request request);

// the remaining functions are main thread only

// makes generation current, which cancels the previous one, and enqueues query. replaces a
// queued query and drops queued visible tasks of older generations
void instance_query(kbl_instance *instance, u64 generation, std::string_view query, const trigger_hit &hit);

// cancels the current generation, leaving none current
void instance_cancel(kbl_instance *instance);

// replaces a queued visible task. ignored without a plugin visible function
void instance_visible(kbl_instance *instance, u64 generation, std::vector<std::string> keys);

// cancels the current generation and enqueues invoke
void instance_invoke(kbl_instance *instance, std::string action_id, std::string item_key);

// like instance_invoke, for submit. the input is wiped once submit returns, or when the call never
// runs. ignored without a plugin submit function
void instance_submit(kbl_instance *instance, std::string action_id, std::string item_key, SecretBuffer input);

// makes the generation an invoke or submit canceled current again, as long as no other generation started
// since. pushes stay closed, images and diagnostics are accepted again, and those staged while it
// was canceled are lost, except the ones invoke_result carries. false when generation isn't the
// canceled one
bool instance_resume(kbl_instance *instance, u64 generation);

// 0 when none is current
u64 instance_generation(const kbl_instance *instance);

// moves the pending updates into out. false when nothing was staged since the last drain. a
// generation change can still leave the moved updates empty
bool instance_drain(kbl_instance *instance, instance_updates *out);
