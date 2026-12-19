#pragma once

#include "core/catalog.h"
#include "core/config.h"
#include "core/i18n.h"
#include "core/results.h"
#include "core/secret.h"
#include "core/trigger.h"
#include "core/types.h"
#include "core/wake.h"
#include "plugin_abi.h"

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// exactly one of plugin and privileged is set
struct instance_params final {
    std::string name;
    const kbl_plugin *plugin = nullptr; // checked by plugin_read_descriptor
    const privileged_plugin *privileged = nullptr;
    config_instance source; // privileged only, what its create receives
    std::string domain;     // translation namespace of the plugin's messages
    std::vector<config_setting> settings;
    std::vector<std::string> languages; // canonical tags, most preferred first
    u32 item_cap = 0;
    bool show_highlights = false; // false clears every pushed item's highlight
    std::string private_dir;
    std::string config_dir;
    std::string home; // absolute, what expand_path puts in place of "~"
    // called from the worker or a plugin thread, without any instance lock held, whenever the
    // instance's updates go from drained to pending
    wake_notify notify;
    // set for privileged plugins only, which read it through instance_catalog, outlives the instance
    const Catalog *catalog = nullptr;
};

// a privileged plugin asks the host from its invoke or submit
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

// privileged plugins only, outside the plugin ABI. every function takes the instance token passed
// to create and has the semantics of the host service of the same name. data is handed over in the
// host's own form without the checks on plugin-supplied data, while generations, the item cap and
// key uniqueness still apply. filter_match, filter_rank and yaml_doc_node serve as they are

// any thread. every configured instance in configuration order, which the host updates on each
// load and on create failures
const Catalog *instance_catalog(const kbl_instance *instance);

// worker thread during invoke or submit only. a later call replaces an earlier one
void instance_request(kbl_instance *instance, host_request request);

u32 instance_item_cap(const kbl_instance *instance);
// both stay valid until destroy returns
const std::string &instance_private_dir(const kbl_instance *instance);
const std::string &instance_config_dir(const kbl_instance *instance);
std::span<const std::string> instance_languages(const kbl_instance *instance);
void instance_log(const kbl_instance *instance, std::string_view message);
bool instance_is_canceled(const kbl_instance *instance, u64 generation);
bool instance_wait(kbl_instance *instance, u64 generation, u32 milliseconds);
void instance_set_layout(kbl_instance *instance, u64 generation, section_layout layout);
void instance_push(kbl_instance *instance, u64 generation, std::vector<result_item> items);
void instance_set_image(kbl_instance *instance, u64 generation, std::string key, item_image image);
void instance_diagnostic(kbl_instance *instance, u64 generation, std::string message);
void instance_follow_up(kbl_instance *instance, result_action action);
// false with an empty out when message can't be rendered
bool instance_translate(const kbl_instance *instance, const i18n_message &message, std::string *out);
std::string instance_expand_path(const kbl_instance *instance, std::string_view path);
// nullptr with error. the instance frees a document through instance_yaml_free, the host frees any
// it still holds after destroy
kbl_yaml_doc *instance_yaml_parse(kbl_instance *instance, std::string_view source, config_diagnostic *error);
kbl_yaml_doc *instance_yaml_load(kbl_instance *instance, std::string_view path, config_diagnostic *error);
void instance_yaml_free(kbl_instance *instance, kbl_yaml_doc *doc);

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
