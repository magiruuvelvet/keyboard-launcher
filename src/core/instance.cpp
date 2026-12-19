#include "core/instance.h"

#include "core/filter.h"
#include "core/i18n.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/privileged.h"
#include "core/str.h"
#include "core/trigger.h"
#include "core/yaml_doc.h"

#include <fmt/format.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <concepts>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

struct instance_task final {
    enum kind_t {
        TASK_QUERY,
        TASK_VISIBLE,
        TASK_INVOKE,
        TASK_SUBMIT,
        TASK_DESTROY,
    };

    kind_t kind = TASK_DESTROY;
    u64 generation = 0;
    std::string query;
    trigger_hit hit;                  // query only
    std::vector<std::string> strings; // keys for visible
    std::string action_id;
    std::string item_key;
    SecretBuffer input; // submit only
};

// per-generation bookkeeping survives drains, updates is what the next drain hands over
struct instance_staging final {
    u64 generation = 0;
    u64 query_generation = 0; // the generation whose query call is running, 0 between calls
    // the generation an invoke canceled, until another one starts. keys and counts stay its own,
    // which lets instance_resume reopen it
    u64 suspended = 0;
    u32 accepted = 0;
    u32 diagnostic_count = 0; // held ones included
    // while invoke runs, diagnostics for the suspended generation collect in held instead of
    // being discarded
    bool invoking = false;
    std::vector<std::string> held;
    std::unordered_set<std::string> keys;
    instance_updates updates;
    bool pending = false;
};

} // namespace

struct kbl_instance final {
    // immutable while the worker runs
    std::string name;
    // exactly one is set
    const kbl_plugin *plugin = nullptr;
    const privileged_plugin *privileged = nullptr;
    config_instance source;
    std::string domain;
    std::vector<config_setting> settings;
    std::vector<std::string> languages;
    u32 item_cap = 0;
    bool show_highlights = false;
    std::string private_dir;
    std::string config_dir;
    std::string home;
    wake_notify notify;
    const Catalog *catalog = nullptr;

    // worker only
    void *plugin_state = nullptr;
    std::optional<result_action> follow_up;
    host_request request = host_request::none;

    std::mutex queue_mutex;
    std::condition_variable queue_changed;
    std::deque<instance_task> tasks;
    bool closed = false;

    // written under state_mutex, read without it by is_canceled
    std::atomic<u64> generation{0};

    std::mutex state_mutex;
    std::condition_variable generation_changed;
    instance_staging staging;

    std::mutex yaml_mutex;
    std::unordered_set<kbl_yaml_doc *> yaml_docs; // parsed and not yet freed

    std::thread worker;
};

namespace {

// the instance whose invoke or submit runs on this thread, which confines follow_up to it
thread_local kbl_instance *invoking = nullptr;

bool canceled(const kbl_instance *instance, u64 generation) {
    return generation == 0 || instance->generation.load(std::memory_order_acquire) != generation;
}

// a generation-scoped update is accepted only for the current generation, and a push only while
// its query call runs. state_mutex held
bool staging_open(const instance_staging &staging, u64 generation) {
    return generation != 0 && staging.generation == generation;
}

bool staging_pushable(const instance_staging &staging, u64 generation) {
    return staging_open(staging, generation) && staging.query_generation == generation;
}

// runs fn under state_mutex. fn returns true when it staged something. the notification happens
// after unlocking and only on the transition from drained to pending
template<std::invocable<instance_staging &> F>
void stage(kbl_instance *instance, F fn) {
    bool wake = false;
    {
        const std::lock_guard<std::mutex> lock{instance->state_mutex};
        if (fn(instance->staging)) {
            wake = !instance->staging.pending;
            instance->staging.pending = true;
        }
    }
    if (wake && instance->notify.fn != nullptr) {
        instance->notify.fn(instance->notify.context);
    }
}

// makes generation current, 0 for none. a suspend keeps the previous generation's bookkeeping
void switch_generation(kbl_instance *instance, u64 generation, bool suspend) {
    {
        const std::lock_guard<std::mutex> lock{instance->state_mutex};
        instance_staging &staging = instance->staging;
        // a second invoke before a resume keeps the generation the first one suspended
        if (!suspend) {
            staging.suspended = 0;
        } else if (staging.generation != 0) {
            staging.suspended = staging.generation;
        }
        staging.generation = generation;
        if (!suspend) {
            staging.accepted = 0;
            staging.diagnostic_count = 0;
            staging.keys.clear();
        }
        staging.updates.section = section_updates{};
        staging.pending = staging.updates.created.has_value() || !staging.updates.invokes.empty();
        instance->generation.store(generation, std::memory_order_release);
    }
    instance->generation_changed.notify_all();
}

void set_generation(kbl_instance *instance, u64 generation) {
    switch_generation(instance, generation, false);
}

void enqueue(kbl_instance *instance, instance_task task) {
    {
        const std::lock_guard<std::mutex> lock{instance->queue_mutex};
        if (instance->closed) {
            return;
        }

        std::deque<instance_task> &tasks = instance->tasks;
        if (task.kind == instance_task::TASK_QUERY) {
            const u64 generation = task.generation;
            std::erase_if(tasks, [generation](const instance_task &queued) {
                return queued.kind == instance_task::TASK_VISIBLE && queued.generation < generation;
            });
        }

        // a query or visible task replaces a queued one of its kind in place
        const instance_task::kind_t kind = task.kind;
        const auto queued = std::find_if(tasks.begin(), tasks.end(), [kind](const instance_task &other) {
            return other.kind == kind;
        });
        const bool replaceable = kind == instance_task::TASK_QUERY || kind == instance_task::TASK_VISIBLE;
        if (replaceable && queued != tasks.end()) {
            *queued = std::move(task);
        } else {
            tasks.push_back(std::move(task));
        }
    }
    instance->queue_changed.notify_one();
}

bool next_task(kbl_instance *instance, instance_task *out) {
    std::unique_lock<std::mutex> lock{instance->queue_mutex};
    instance->queue_changed.wait(lock, [instance] {
        return !instance->tasks.empty();
    });
    *out = std::move(instance->tasks.front());
    instance->tasks.pop_front();
    return out->kind != instance_task::TASK_DESTROY;
}

void set_query_generation(kbl_instance *instance, u64 generation) {
    const std::lock_guard<std::mutex> lock{instance->state_mutex};
    instance->staging.query_generation = generation;
}

// returns the diagnostics held since the previous call
std::vector<std::string> set_invoking(kbl_instance *instance, bool invoking) {
    const std::lock_guard<std::mutex> lock{instance->state_mutex};
    instance->staging.invoking = invoking;
    return std::exchange(instance->staging.held, {});
}

std::vector<kbl_str> str_list(const std::vector<std::string> &strings) {
    std::vector<kbl_str> out;
    out.reserve(strings.size());
    for (const std::string &s : strings) {
        out.push_back(str_from(s));
    }
    return out;
}

bool has_visible(const kbl_instance *instance) {
    return instance->privileged != nullptr ? instance->privileged->visible != nullptr
                                           : instance->plugin->visible != nullptr;
}

bool has_submit(const kbl_instance *instance) {
    return instance->privileged != nullptr ? instance->privileged->submit != nullptr
                                           : instance->plugin->submit != nullptr;
}

invoke_disposition abi_disposition(u32 disposition) {
    switch (disposition) {
        case KBL_INVOKE_KEEP_SHOWN:
            return invoke_disposition::keep_shown;
        case KBL_INVOKE_KEEP_RESULTS:
            return invoke_disposition::keep_results;
        // the inert choice for an unknown disposition
        default:
            return invoke_disposition::hide;
    }
}

void run_query(kbl_instance *instance, const instance_task &task) {
    if (instance->privileged != nullptr) {
        privileged_match match;
        match.query = task.query;
        match.trigger_index = task.hit.trigger_index;
        match.captures = task.hit.captures;
        instance->privileged->query(instance->plugin_state, task.generation, match);
        return;
    }

    const std::size_t count = task.hit.captures.size();
    std::vector<kbl_str> captures;
    captures.reserve(count);
    // std::vector<bool> has no contiguous bool storage to hand out
    const std::unique_ptr<bool[]> capture_set = std::make_unique<bool[]>(count);
    for (std::size_t i = 0; i < count; ++i) {
        const std::optional<std::string> &capture = task.hit.captures[i];
        captures.push_back(capture.has_value() ? str_from(*capture) : str_from(""));
        capture_set[i] = capture.has_value();
    }

    kbl_match match{};
    match.query = str_from(task.query);
    match.trigger_index = task.hit.trigger_index;
    match.captures = captures.data();
    match.capture_set = capture_set.get();
    match.capture_count = static_cast<u32>(count);
    instance->plugin->query(instance->plugin_state, task.generation, &match);
}

// instance_submit and instance_visible enqueue only for a plugin with the function
invoke_disposition run_invoke(kbl_instance *instance, const instance_task &task) {
    const bool submit = task.kind == instance_task::TASK_SUBMIT;
    if (const privileged_plugin *privileged = instance->privileged; privileged != nullptr) {
        return submit ? privileged->submit(instance->plugin_state, task.action_id, task.item_key, task.input.view())
                      : privileged->invoke(instance->plugin_state, task.action_id, task.item_key);
    }
    const kbl_plugin *plugin = instance->plugin;
    const kbl_str action_id = str_from(task.action_id);
    const kbl_str item_key = str_from(task.item_key);
    return abi_disposition(
        submit ? plugin->submit(instance->plugin_state, action_id, item_key, str_from(task.input.view()))
               : plugin->invoke(instance->plugin_state, action_id, item_key));
}

void run_task(kbl_instance *instance, instance_task *task) {
    switch (task->kind) {
        case instance_task::TASK_QUERY: {
            set_query_generation(instance, task->generation);
            run_query(instance, *task);
            set_query_generation(instance, 0);
            break;
        }
        case instance_task::TASK_VISIBLE: {
            if (instance->privileged != nullptr) {
                instance->privileged->visible(instance->plugin_state, task->generation, task->strings);
                break;
            }
            const std::vector<kbl_str> keys = str_list(task->strings);
            instance->plugin->visible(
                instance->plugin_state, task->generation, keys.data(), static_cast<u32>(keys.size()));
            break;
        }
        case instance_task::TASK_INVOKE:
        case instance_task::TASK_SUBMIT: {
            instance->follow_up.reset();
            instance->request = host_request::none;
            invoking = instance;
            set_invoking(instance, true);
            const invoke_disposition disposition = run_invoke(instance, *task);
            task->input = SecretBuffer{};
            std::vector<std::string> held = set_invoking(instance, false);
            invoking = nullptr;

            invoke_result result;
            result.disposition = disposition;
            result.follow_up = std::move(instance->follow_up);
            result.request = instance->request;
            result.diagnostics = std::move(held);
            instance->follow_up.reset();
            stage(instance, [&result](instance_staging &staging) {
                staging.updates.invokes.push_back(std::move(result));
                return true;
            });
            break;
        }
        case instance_task::TASK_DESTROY:
        default:
            break;
    }
}

const kbl_host *host_services();

void worker_main(kbl_instance *instance) {
    const bool created = instance->privileged != nullptr
                             ? instance->privileged->create(instance, instance->source, &instance->plugin_state)
                             : instance->plugin->create(host_services(), instance, &instance->plugin_state);
    stage(instance, [created](instance_staging &staging) {
        staging.updates.created = created;
        return true;
    });

    if (!created) {
        const std::lock_guard<std::mutex> lock{instance->queue_mutex};
        instance->closed = true;
        instance->tasks.clear();
        return;
    }

    instance_task task;
    while (next_task(instance, &task)) {
        run_task(instance, &task);
    }
    if (instance->privileged != nullptr) {
        instance->privileged->destroy(instance->plugin_state);
    } else {
        instance->plugin->destroy(instance->plugin_state);
    }
}

// copies a plugin string for a service call. a violation is logged and the call discarded
bool service_string(const kbl_instance *instance, const char *service, kbl_str value, std::string *out) {
    const str_status status = str_copy(value, out);
    if (status != str_status::ok) {
        log_print(instance->name, "{} discarded: {}", service, str_status_message("argument", value, status));
        return false;
    }
    return true;
}

const config_setting *find_setting(const kbl_instance *instance, const char *service, kbl_str key) {
    std::string name;
    if (!service_string(instance, service, key, &name)) {
        return nullptr;
    }
    for (const config_setting &setting : instance->settings) {
        if (setting.key == name) {
            return &setting;
        }
    }
    return nullptr;
}

bool host_setting(kbl_instance *instance, kbl_str key, u32 index, kbl_str *out) {
    const config_setting *setting = out != nullptr ? find_setting(instance, "setting", key) : nullptr;
    if (setting == nullptr || index >= setting->values.size()) {
        return false;
    }
    *out = str_from(setting->values[index]);
    return true;
}

bool host_setting_count(kbl_instance *instance, kbl_str key, u32 *count) {
    const config_setting *setting = count != nullptr ? find_setting(instance, "setting count", key) : nullptr;
    if (setting == nullptr) {
        return false;
    }
    *count = static_cast<u32>(setting->values.size());
    return true;
}

u32 host_item_cap(kbl_instance *instance) {
    return instance->item_cap;
}

kbl_str host_private_dir(kbl_instance *instance) {
    return str_from(instance->private_dir);
}

kbl_str host_config_dir(kbl_instance *instance) {
    return str_from(instance->config_dir);
}

bool follow_up_allowed(const kbl_instance *instance) {
    if (invoking != instance) {
        log_print(instance->name, "follow_up discarded: called outside invoke");
        return false;
    }
    return true;
}

void set_follow_up(kbl_instance *instance, result_action action) {
    if (action.kind == action_kind::invoke || action.kind == action_kind::prompt) {
        log_print(instance->name, "follow_up discarded: {} can't be a follow-up", results_kind_name(action.kind));
        return;
    }
    instance->follow_up = std::move(action);
}

void host_follow_up(kbl_instance *instance, const kbl_action *action) {
    if (!follow_up_allowed(instance)) {
        return;
    }
    if (action == nullptr) {
        log_print(instance->name, "follow_up discarded: no action");
        return;
    }

    result_action copy;
    std::string error;
    if (!results_copy_action(*action, &copy, &error)) {
        log_print(instance->name, "follow_up discarded: {}", error);
        return;
    }
    set_follow_up(instance, std::move(copy));
}

void host_log(kbl_instance *instance, kbl_str message) {
    std::string text;
    if (service_string(instance, "log", message, &text)) {
        log_write(instance->name, text);
    }
}

bool host_is_canceled(kbl_instance *instance, u64 generation) {
    return canceled(instance, generation);
}

bool host_wait(kbl_instance *instance, u64 generation, u32 milliseconds) {
    std::unique_lock<std::mutex> lock{instance->state_mutex};
    const bool stopped =
        instance->generation_changed.wait_for(lock, std::chrono::milliseconds{milliseconds}, [instance, generation] {
            return canceled(instance, generation);
        });
    return !stopped;
}

void stage_layout(kbl_instance *instance, u64 generation, section_layout layout) {
    stage(instance, [generation, layout](instance_staging &staging) {
        if (!staging_open(staging, generation)) {
            return false;
        }
        staging.updates.section.layout = layout;
        return true;
    });
}

void host_set_layout(kbl_instance *instance, u64 generation, u32 layout) {
    section_layout value;
    if (!results_layout(layout, &value)) {
        log_print(instance->name, "set_layout discarded: layout {} is unknown", layout);
        return;
    }
    stage_layout(instance, generation, value);
}

// remaining cap of a running query's generation, 0 once it is superseded or has returned
u32 push_room(kbl_instance *instance, u64 generation) {
    const std::lock_guard<std::mutex> lock{instance->state_mutex};
    const instance_staging &staging = instance->staging;
    if (!staging_pushable(staging, generation)) {
        return 0;
    }
    return instance->item_cap - std::min(staging.accepted, instance->item_cap);
}

// a prompt action needs the plugin's submit to deliver its input
bool prompts_submittable(const kbl_instance *instance, const result_item &item, std::string *error) {
    if (has_submit(instance)) {
        return true;
    }
    for (std::size_t i = 0; i < item.actions.size(); ++i) {
        if (item.actions[i].kind == action_kind::prompt) {
            *error = fmt::format("actions[{}] is a prompt, the plugin has no submit", i);
            return false;
        }
    }
    return true;
}

// takes items up to the remaining cap of a running query's generation, dropping and logging keys
// already pushed in it. checks under the lock, since another thread may have pushed for the same
// generation since a caller's push_room
void stage_items(kbl_instance *instance, u64 generation, std::vector<result_item> items) {
    if (!instance->show_highlights) {
        for (result_item &item : items) {
            item.highlight = false;
        }
    }

    std::vector<std::string> duplicates;
    const u32 cap = instance->item_cap;
    stage(instance, [generation, cap, &items, &duplicates](instance_staging &staging) {
        if (!staging_pushable(staging, generation)) {
            return false;
        }

        const u32 before = staging.accepted;
        for (result_item &item : items) {
            if (staging.accepted >= cap) {
                break;
            }
            if (!staging.keys.insert(item.key).second) {
                duplicates.push_back(std::move(item.key));
                continue;
            }
            staging.updates.section.items.push_back(std::move(item));
            ++staging.accepted;
        }
        return staging.accepted != before;
    });

    for (const std::string &key : duplicates) {
        log_print(instance->name, "item dropped: key {} was already pushed", key);
    }
}

void host_push_items(kbl_instance *instance, u64 generation, const kbl_item *items, u32 count) {
    const u32 room = push_room(instance, generation);
    if (room == 0 || count == 0) {
        return;
    }
    if (items == nullptr) {
        log_print(instance->name, "push_items discarded: items is null with count {}", count);
        return;
    }

    // copying happens outside the lock, entries past the remaining cap are never read
    std::vector<result_item> copies;
    copies.reserve(std::min(room, count));
    for (u32 i = 0; i < count && copies.size() < room; ++i) {
        result_item item;
        std::string error;
        if (results_copy_item(items[i], &item, &error) && prompts_submittable(instance, item, &error)) {
            copies.push_back(std::move(item));
        } else {
            log_print(instance->name, "item {} dropped: {}", i, error);
        }
    }
    stage_items(instance, generation, std::move(copies));
}

void stage_image(kbl_instance *instance, u64 generation, image_update update) {
    // a key outside the section, such as one beyond the cap, has nothing to update
    stage(instance, [generation, &update](instance_staging &staging) {
        if (!staging_open(staging, generation) || !staging.keys.contains(update.key)) {
            return false;
        }
        staging.updates.section.images.push_back(std::move(update));
        return true;
    });
}

void host_set_image(kbl_instance *instance, u64 generation, kbl_str key, u32 image_kind, kbl_str image) {
    image_update update;
    if (!service_string(instance, "set_image", key, &update.key)) {
        return;
    }
    if (std::string error; !results_copy_image(image_kind, image, &update.image, &error)) {
        log_print(instance->name, "set_image discarded: {}", error);
        return;
    }
    stage_image(instance, generation, std::move(update));
}

// an empty text is discarded
void stage_diagnostic(kbl_instance *instance, u64 generation, std::string text) {
    if (text.empty()) {
        return;
    }

    bool over_limit = false;
    stage(instance, [generation, &text, &over_limit](instance_staging &staging) {
        // a generation started meanwhile resets suspended, which ends holding
        const bool hold =
            staging.invoking && generation != 0 && staging.generation == 0 && staging.suspended == generation;
        if (!hold && !staging_open(staging, generation)) {
            return false;
        }
        if (staging.diagnostic_count >= KBL_MAX_DIAGNOSTICS) {
            over_limit = true;
            return false;
        }
        ++staging.diagnostic_count;
        if (hold) {
            staging.held.push_back(std::move(text));
            return false; // travels with the invoke result, nothing to drain
        }
        staging.updates.section.diagnostics.push_back(std::move(text));
        return true;
    });

    if (over_limit) {
        log_print(instance->name, "diagnostic discarded: the limit is {} per generation", +KBL_MAX_DIAGNOSTICS);
    }
}

void host_diagnostic(kbl_instance *instance, u64 generation, kbl_str message) {
    std::string text;
    if (message.len == 0 || !service_string(instance, "diagnostic", message, &text)) {
        return;
    }
    stage_diagnostic(instance, generation, std::move(text));
}

// nullptr passes through
kbl_yaml_doc *track_yaml(kbl_instance *instance, kbl_yaml_doc *doc) {
    if (doc != nullptr) {
        const std::lock_guard<std::mutex> lock{instance->yaml_mutex};
        instance->yaml_docs.insert(doc);
    }
    return doc;
}

kbl_yaml_doc *load_yaml(kbl_instance *instance, std::string_view path, config_diagnostic *failure) {
    if (path.empty()) {
        failure->message = "path is empty";
        return nullptr;
    }
    if (path.find('\0') != std::string_view::npos) {
        failure->message = "path contains a NUL byte";
        return nullptr;
    }
    const std::string resolved = path.front() == '/' ? std::string{path} : paths_join(instance->config_dir, path);
    return track_yaml(instance, yaml_doc_load(resolved, failure));
}

kbl_yaml_doc *abi_yaml_result(kbl_yaml_doc *doc, const config_diagnostic &failure, kbl_yaml_error *error) {
    if (doc == nullptr) {
        yaml_doc_error(failure, error);
    }
    return doc;
}

kbl_yaml_doc *host_yaml_parse(kbl_instance *instance, kbl_str source, kbl_yaml_error *error) {
    config_diagnostic failure;
    if (source.ptr == nullptr && source.len != 0) {
        failure.message = fmt::format("source is null with length {}", source.len);
        return abi_yaml_result(nullptr, failure, error);
    }
    return abi_yaml_result(track_yaml(instance, yaml_doc_parse(str_view(source), &failure)), failure, error);
}

kbl_yaml_doc *host_yaml_load(kbl_instance *instance, kbl_str path, kbl_yaml_error *error) {
    config_diagnostic failure;
    std::string text;
    if (const str_status status = str_copy(path, &text); status != str_status::ok) {
        failure.message = str_status_message("path", path, status);
        return abi_yaml_result(nullptr, failure, error);
    }
    return abi_yaml_result(load_yaml(instance, text, &failure), failure, error);
}

void host_yaml_free(kbl_instance *instance, kbl_yaml_doc *doc) {
    if (doc == nullptr) {
        return;
    }
    {
        const std::lock_guard<std::mutex> lock{instance->yaml_mutex};
        if (instance->yaml_docs.erase(doc) == 0) {
            doc = nullptr;
        }
    }
    if (doc == nullptr) {
        log_print(instance->name, "yaml_free discarded: not a live document of this instance");
        return;
    }
    yaml_doc_free(doc);
}

// copies every string of a plugin message, then translates the copy. false after logging a
// violation
bool translate_copy(const kbl_instance *instance, const kbl_message *message, std::string *out) {
    if (message == nullptr) {
        log_print(instance->name, "translate discarded: no message");
        return false;
    }
    if (message->arg_count > KBL_MAX_MESSAGE_ARGS) {
        log_print(
            instance->name, "translate discarded: {} arguments, the limit is {}", message->arg_count,
            +KBL_MAX_MESSAGE_ARGS);
        return false;
    }
    if (message->args == nullptr && message->arg_count != 0) {
        log_print(instance->name, "translate discarded: args is null with count {}", message->arg_count);
        return false;
    }

    std::string context;
    std::string singular;
    std::string plural;
    // names and values alternate
    std::vector<std::string> strings(2 * message->arg_count);
    const auto copy = [instance](std::string_view field, kbl_str value, std::string *to) {
        const str_status status = str_copy(value, to);
        if (status != str_status::ok) {
            log_print(instance->name, "translate discarded: {}", str_status_message(field, value, status));
        }
        return status == str_status::ok;
    };
    if (!copy("context", message->context, &context) ||
        !copy("singular", message->singular, &singular) ||
        !copy("plural", message->plural, &plural)) {
        return false;
    }
    std::vector<i18n_arg> args(message->arg_count);
    for (u32 i = 0; i < message->arg_count; ++i) {
        const kbl_arg &arg = message->args[i];
        if (!copy(fmt::format("args[{}].name", i), arg.name, &strings[2 * i]) ||
            !copy(fmt::format("args[{}].value", i), arg.value, &strings[2 * i + 1])) {
            return false;
        }
        args[i] = i18n_arg{strings[2 * i], strings[2 * i + 1]};
    }

    i18n_message copied;
    copied.context = context;
    copied.singular = singular;
    copied.plural = plural;
    copied.count = message->count;
    copied.args = args;
    return i18n_translate(instance->domain, copied, out);
}

// the buffer contract shared by translate and expand_path
size_t write_plugin_buffer(std::string_view result, char *out, size_t capacity) {
    if (out != nullptr && capacity > result.size()) {
        std::memcpy(out, result.data(), result.size());
        out[result.size()] = '\0';
    }
    return result.size();
}

size_t host_translate(kbl_instance *instance, const kbl_message *message, char *out, size_t capacity) {
    std::string result;
    if (!translate_copy(instance, message, &result)) {
        result.clear();
    }
    return write_plugin_buffer(result, out, capacity);
}

size_t host_expand_path(kbl_instance *instance, kbl_str path, char *out, size_t capacity) {
    std::string text;
    const str_status status = str_copy(path, &text);
    if (status != str_status::ok) {
        log_print(instance->name, "expand_path discarded: {}", str_status_message("path", path, status));
        return write_plugin_buffer("", out, capacity);
    }
    std::string result = paths_expand_home(text, instance->home);
    if (result.size() > KBL_MAX_STR_LEN) {
        log_print(
            instance->name, "expand_path discarded: the result is {} bytes long, the limit is {}", result.size(),
            +KBL_MAX_STR_LEN);
        result.clear();
    }
    return write_plugin_buffer(result, out, capacity);
}

bool host_language(kbl_instance *instance, u32 index, kbl_str *out) {
    if (out == nullptr || index >= instance->languages.size()) {
        return false;
    }
    *out = str_from(instance->languages[index]);
    return true;
}

const kbl_host HOST_SERVICES = {
    host_setting,
    host_setting_count,
    host_item_cap,
    host_private_dir,
    host_config_dir,
    host_language,
    host_log,
    host_is_canceled,
    host_wait,
    host_set_layout,
    host_push_items,
    host_set_image,
    host_diagnostic,
    host_follow_up,
    host_translate,
    host_expand_path,
    filter_match,
    filter_rank,
    host_yaml_parse,
    host_yaml_load,
    yaml_doc_node,
    host_yaml_free,
};

const kbl_host *host_services() {
    return &HOST_SERVICES;
}

} // namespace

void instance_destroy::operator()(kbl_instance *instance) const {
    // pruning comes first. canceling wakes the worker, which must not pick up a doomed task
    {
        const std::lock_guard<std::mutex> lock{instance->queue_mutex};
        if (!instance->closed) {
            // both belong to canceled generations and could not show anything
            std::erase_if(instance->tasks, [](const instance_task &task) {
                return task.kind == instance_task::TASK_QUERY || task.kind == instance_task::TASK_VISIBLE;
            });
            instance_task task;
            task.kind = instance_task::TASK_DESTROY;
            instance->tasks.push_back(std::move(task));
            instance->closed = true;
        }
    }
    instance->queue_changed.notify_one();
    set_generation(instance, 0);

    if (instance->worker.joinable()) {
        instance->worker.join();
    }
    // no plugin code runs any longer, which leaves the set without contention
    if (!instance->yaml_docs.empty()) {
        log_print(instance->name, "freed YAML documents still held after destroy: {}", instance->yaml_docs.size());
        for (kbl_yaml_doc *doc : instance->yaml_docs) {
            yaml_doc_free(doc);
        }
    }
    delete instance;
}

instance_ptr instance_start(instance_params params) {
    kbl_instance *instance = new (std::nothrow) kbl_instance{};
    if (instance == nullptr) {
        return nullptr;
    }

    instance->name = std::move(params.name);
    instance->plugin = params.plugin;
    instance->privileged = params.privileged;
    instance->source = std::move(params.source);
    instance->domain = std::move(params.domain);
    instance->settings = std::move(params.settings);
    instance->languages = std::move(params.languages);
    instance->item_cap = params.item_cap;
    instance->show_highlights = params.show_highlights;
    instance->private_dir = std::move(params.private_dir);
    instance->config_dir = std::move(params.config_dir);
    instance->home = std::move(params.home);
    instance->notify = params.notify;
    instance->catalog = params.catalog;
    instance->worker = std::thread{worker_main, instance};
    return instance_ptr{instance};
}

const Catalog *instance_catalog(const kbl_instance *instance) {
    return instance->catalog;
}

void instance_request(kbl_instance *instance, host_request request) {
    if (invoking != instance) {
        log_print(instance->name, "host request discarded: called outside invoke");
        return;
    }
    instance->request = request;
}

u32 instance_item_cap(const kbl_instance *instance) {
    return instance->item_cap;
}

const std::string &instance_private_dir(const kbl_instance *instance) {
    return instance->private_dir;
}

const std::string &instance_config_dir(const kbl_instance *instance) {
    return instance->config_dir;
}

std::span<const std::string> instance_languages(const kbl_instance *instance) {
    return instance->languages;
}

void instance_log(const kbl_instance *instance, std::string_view message) {
    log_write(instance->name, message);
}

bool instance_is_canceled(const kbl_instance *instance, u64 generation) {
    return canceled(instance, generation);
}

bool instance_wait(kbl_instance *instance, u64 generation, u32 milliseconds) {
    return host_wait(instance, generation, milliseconds);
}

void instance_set_layout(kbl_instance *instance, u64 generation, section_layout layout) {
    stage_layout(instance, generation, layout);
}

void instance_push(kbl_instance *instance, u64 generation, std::vector<result_item> items) {
    stage_items(instance, generation, std::move(items));
}

void instance_set_image(kbl_instance *instance, u64 generation, std::string key, item_image image) {
    stage_image(instance, generation, image_update{std::move(key), std::move(image)});
}

void instance_diagnostic(kbl_instance *instance, u64 generation, std::string message) {
    stage_diagnostic(instance, generation, std::move(message));
}

void instance_follow_up(kbl_instance *instance, result_action action) {
    if (follow_up_allowed(instance)) {
        set_follow_up(instance, std::move(action));
    }
}

bool instance_translate(const kbl_instance *instance, const i18n_message &message, std::string *out) {
    return i18n_translate(instance->domain, message, out);
}

std::string instance_expand_path(const kbl_instance *instance, std::string_view path) {
    return paths_expand_home(path, instance->home);
}

kbl_yaml_doc *instance_yaml_parse(kbl_instance *instance, std::string_view source, config_diagnostic *error) {
    return track_yaml(instance, yaml_doc_parse(source, error));
}

kbl_yaml_doc *instance_yaml_load(kbl_instance *instance, std::string_view path, config_diagnostic *error) {
    return load_yaml(instance, path, error);
}

void instance_yaml_free(kbl_instance *instance, kbl_yaml_doc *doc) {
    host_yaml_free(instance, doc);
}

void instance_query(kbl_instance *instance, u64 generation, std::string_view query, const trigger_hit &hit) {
    set_generation(instance, generation);

    instance_task task;
    task.kind = instance_task::TASK_QUERY;
    task.generation = generation;
    task.query.assign(query);
    task.hit.trigger_index = hit.trigger_index;
    task.hit.captures = hit.captures;
    enqueue(instance, std::move(task));
}

void instance_cancel(kbl_instance *instance) {
    set_generation(instance, 0);
}

void instance_visible(kbl_instance *instance, u64 generation, std::vector<std::string> keys) {
    if (!has_visible(instance)) {
        return;
    }

    instance_task task;
    task.kind = instance_task::TASK_VISIBLE;
    task.generation = generation;
    task.strings = std::move(keys);
    enqueue(instance, std::move(task));
}

void instance_invoke(kbl_instance *instance, std::string action_id, std::string item_key) {
    switch_generation(instance, 0, true);

    instance_task task;
    task.kind = instance_task::TASK_INVOKE;
    task.action_id = std::move(action_id);
    task.item_key = std::move(item_key);
    enqueue(instance, std::move(task));
}

// a task dropped by a closed queue wipes its input as it goes
void instance_submit(kbl_instance *instance, std::string action_id, std::string item_key, SecretBuffer input) {
    if (!has_submit(instance)) {
        return;
    }
    switch_generation(instance, 0, true);

    instance_task task;
    task.kind = instance_task::TASK_SUBMIT;
    task.action_id = std::move(action_id);
    task.item_key = std::move(item_key);
    task.input = std::move(input);
    enqueue(instance, std::move(task));
}

bool instance_resume(kbl_instance *instance, u64 generation) {
    {
        const std::lock_guard<std::mutex> lock{instance->state_mutex};
        instance_staging &staging = instance->staging;
        if (generation == 0 || staging.generation != 0 || staging.suspended != generation) {
            return false;
        }
        staging.generation = generation;
        staging.suspended = 0;
        instance->generation.store(generation, std::memory_order_release);
    }
    instance->generation_changed.notify_all();
    return true;
}

u64 instance_generation(const kbl_instance *instance) {
    return instance->generation.load(std::memory_order_acquire);
}

bool instance_drain(kbl_instance *instance, instance_updates *out) {
    const std::lock_guard<std::mutex> lock{instance->state_mutex};
    instance_staging &staging = instance->staging;
    if (!staging.pending) {
        return false;
    }

    *out = std::move(staging.updates);
    out->section.generation = staging.generation;
    staging.updates = instance_updates{};
    staging.pending = false;
    return true;
}
