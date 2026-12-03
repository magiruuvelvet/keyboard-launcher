#pragma once

#include "core/config.h"
#include "core/plugin_abi.h"
#include "core/results.h"
#include "core/trigger.h"
#include "core/types.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// called from the worker or a plugin thread, without any instance lock held, whenever the
// instance's updates go from drained to pending
struct instance_notify final {
    void (*fn)(void *context) = nullptr;
    void *context = nullptr;
};

struct instance_params final {
    std::string name;
    const kbl_plugin *plugin = nullptr; // checked by plugin_read_descriptor
    std::vector<config_setting> settings;
    u32 item_cap = 0;
    std::string private_dir;
    std::string config_dir;
    instance_notify notify;
};

struct image_update final {
    std::string key;
    std::string image;
};

// follow_up replaces the disposition when set
struct invoke_result final {
    bool keep_shown = false;
    std::optional<result_action> follow_up;
};

// everything staged since the previous drain. layout, items, images and diagnostics belong to
// generation; images only name keys pushed in it, and apply after items
struct instance_updates final {
    std::optional<bool> created; // the outcome of create, in the first drain after it
    std::vector<invoke_result> invokes;
    u64 generation = 0;
    std::optional<section_layout> layout;
    std::vector<result_item> items;
    std::vector<image_update> images;
    std::vector<std::string> diagnostics;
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

// 0 when none is current
u64 instance_generation(const kbl_instance *instance);

// moves the pending updates into out. false when nothing was staged since the last drain; a
// generation change can still leave the moved updates empty
bool instance_drain(kbl_instance *instance, instance_updates *out);
