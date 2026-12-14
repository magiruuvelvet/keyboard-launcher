#include "core/plugin_abi.h"
#include "core/str.h"
#include "core/types.h"
#include "core/utf8.h"
#include "plugins/pass/pass_entry.h"

#include <gio/gio.h>
#include <glib-object.h>
#include <glib.h>
#include <libsecret/secret.h>

#include <cstddef>
#include <iterator>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view DEFAULT_ICON = "password-copy";
constexpr std::string_view DEFAULT_USERNAME_ATTRIBUTES[] = {"UserName", "username", "user"};

constexpr kbl_str COPY_SECRET_ID = str_from("copy-secret");
constexpr kbl_str UNLOCK_ID = str_from("unlock");
constexpr std::string_view UNLOCK_KEY = "unlock"; // object paths start with '/'
constexpr u32 MAX_ENTRY_ACTIONS = 2;

struct pass_state final {
    const kbl_host *host;
    kbl_instance *instance;
    std::string collection;
    bool by_path = false;
    pass_username_rules username;
    std::string image;
    u32 image_kind = KBL_IMAGE_ICON;
    u64 generation = 0; // of the latest query, which diagnostics during invoke belong to
};

template<typename F>
struct scope_guard final {
    F fn;

    explicit scope_guard(F &&f) : fn(std::move(f)) {}

    ~scope_guard() {
        this->fn();
    }

    scope_guard(const scope_guard &) = delete;
    scope_guard &operator=(const scope_guard &) = delete;
};

// hands slot to release at scope exit unless it is null by then. a slot emptied with std::exchange
// has passed its ownership on
template<typename T, typename R>
auto release_at_exit(T *&slot, R release) {
    return scope_guard{[&slot, release] {
        if (slot != nullptr) {
            release(slot);
        }
    }};
}

void free_object_list(GList *list) {
    g_list_free_full(list, g_object_unref);
}

// libsecret's proxies subscribe to D-Bus signals on the thread-default main context. without a
// private one that is the global default context, which the GUI thread's event loop may iterate
// while the worker uses the same objects, and libsecret objects are not thread-safe. every object
// is released inside fn, before the context goes away with whatever it still queued
template<typename F>
auto with_private_context(F fn) {
    GMainContext *context = g_main_context_new();
    g_main_context_push_thread_default(context);
    const auto guard = scope_guard{[context] {
        g_main_context_pop_thread_default(context);
        g_main_context_unref(context);
    }};
    return fn();
}

// reports message as a plugin diagnostic and logs it with the cause
void fail(
    const pass_state &s, u64 generation, std::string_view text, std::span<const kbl_arg> args = {},
    const GError *cause = nullptr) {
    const std::string message = str_translate(s.host, s.instance, text, args);
    s.host->diagnostic(s.instance, generation, str_from(message));

    std::string line = message;
    if (cause != nullptr && cause->message != nullptr) {
        line.append(": ").append(cause->message);
    }
    s.host->log(s.instance, str_from(line));
}

// SecretItem derives from GDBusProxy, whose instance struct is its first member. the cast stands
// in for G_DBUS_PROXY, which expands to a C-style cast
std::string_view object_path(SecretItem *item) {
    const gchar *path = g_dbus_proxy_get_object_path(reinterpret_cast<GDBusProxy *>(item));
    return path != nullptr ? std::string_view{path} : std::string_view{};
}

// false with the reason
bool read_settings(const kbl_host *host, kbl_instance *instance, pass_state *s, std::string *error) {
    kbl_str collection{};
    if (!host->setting(instance, str_from("collection"), 0, &collection) || collection.len == 0) {
        *error = "collection is required";
        return false;
    }
    s->collection = str_view(collection);
    s->by_path = s->collection.starts_with('/');

    u32 count = 0;
    if (!host->setting_count(instance, str_from("username_attributes"), &count)) {
        s->username.attributes.assign(std::begin(DEFAULT_USERNAME_ATTRIBUTES), std::end(DEFAULT_USERNAME_ATTRIBUTES));
    } else if (count == 0) {
        *error = "username_attributes is an empty list";
        return false;
    }
    for (u32 i = 0; i < count; ++i) {
        kbl_str name{};
        if (!host->setting(instance, str_from("username_attributes"), i, &name) || name.len == 0) {
            *error = "username_attributes holds an empty name";
            return false;
        }
        s->username.attributes.emplace_back(str_view(name));
    }
    if (!str_setting_bool(host, instance, "username_skip_label_name", &s->username.skip_label_name)) {
        *error = "username_skip_label_name is neither true nor false";
        return false;
    }

    return str_setting_image(host, instance, "icon", DEFAULT_ICON, &s->image, &s->image_kind, error);
}

bool pass_create(const kbl_host *host, kbl_instance *instance, void **state) {
    pass_state *s = new (std::nothrow) pass_state{};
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

void pass_destroy(void *state) {
    delete static_cast<pass_state *>(state);
}

// opens the service and the configured collection into the caller's slots. a failure is reported for generation
bool open_collection(const pass_state &s, u64 generation, SecretService **service, SecretCollection **collection) {
    GError *error = nullptr;
    const auto error_guard = release_at_exit(error, g_error_free);

    const SecretServiceFlags flags = s.by_path ? SECRET_SERVICE_NONE : SECRET_SERVICE_LOAD_COLLECTIONS;
    *service = secret_service_open_sync(secret_service_get_type(), nullptr, flags, nullptr, &error);
    if (*service == nullptr) {
        fail(s, generation, "The Secret Service is unreachable", {}, error);
        return false;
    }

    const kbl_arg args[] = {{str_from("collection"), str_from(s.collection)}};

    if (s.by_path) {
        *collection = secret_collection_new_for_dbus_path_sync(
            *service, s.collection.c_str(), SECRET_COLLECTION_NONE, nullptr, &error);
        if (*collection != nullptr) {
            return true;
        }
        const bool missing = g_error_matches(error, g_dbus_error_quark(), G_DBUS_ERROR_UNKNOWN_METHOD) ||
                             g_error_matches(error, g_dbus_error_quark(), G_DBUS_ERROR_UNKNOWN_OBJECT) ||
                             g_error_matches(error, secret_error_get_quark(), SECRET_ERROR_NO_SUCH_OBJECT);
        if (missing) {
            fail(s, generation, "No collection exists at {collection}", args, error);
        } else {
            fail(s, generation, "Cannot open the collection {collection}", args, error);
        }
        return false;
    }

    GList *collections = secret_service_get_collections(*service);
    const auto collections_guard = release_at_exit(collections, free_object_list);

    u32 matches = 0;
    for (GList *node = collections; node != nullptr; node = node->next) {
        SecretCollection *candidate = static_cast<SecretCollection *>(node->data);
        gchar *label = secret_collection_get_label(candidate);
        const auto label_guard = release_at_exit(label, g_free);

        if (label == nullptr || s.collection != label) {
            continue;
        }
        ++matches;
        if (*collection == nullptr) {
            *collection = static_cast<SecretCollection *>(g_object_ref(candidate));
        }
    }

    if (matches == 0) {
        fail(s, generation, "No collection is labeled {collection}", args);
        return false;
    }
    if (matches > 1) {
        fail(s, generation, "Several collections are labeled {collection}", args);
        return false;
    }

    return true;
}

// the collection's items, loaded into the caller's slot. a failure is reported for generation
bool load_items(const pass_state &s, u64 generation, SecretCollection *collection, GList **items) {
    GError *error = nullptr;
    const auto error_guard = release_at_exit(error, g_error_free);

    if (!secret_collection_load_items_sync(collection, nullptr, &error)) {
        const kbl_arg args[] = {{str_from("collection"), str_from(s.collection)}};
        fail(s, generation, "Cannot read the items of the collection {collection}", args, error);
        return false;
    }

    *items = secret_collection_get_items(collection);
    return true;
}

pass_entry entry_of(const pass_state &s, SecretItem *item) {
    gchar *label = secret_item_get_label(item);
    const auto label_guard = release_at_exit(label, g_free);
    GHashTable *attributes = secret_item_get_attributes(item);
    const auto attributes_guard = release_at_exit(attributes, g_hash_table_unref);

    std::vector<pass_attribute> pairs;
    if (attributes != nullptr) {
        GHashTableIter iter;
        g_hash_table_iter_init(&iter, attributes);
        gpointer name = nullptr;
        gpointer value = nullptr;

        while (g_hash_table_iter_next(&iter, &name, &value)) {
            pairs.push_back(pass_attribute{static_cast<const char *>(name), static_cast<const char *>(value)});
        }
    }

    const std::string_view label_text = label != nullptr ? std::string_view{label} : std::string_view{};
    return pass_entry_make(object_path(item), label_text, pairs, s.username);
}

void push_unlock_item(const pass_state &s, u64 generation, SecretCollection *collection) {
    gchar *label = secret_collection_get_label(collection);
    const auto label_guard = release_at_exit(label, g_free);
    const std::string_view name = label != nullptr && label[0] != '\0' ? std::string_view{label} : s.collection;

    const kbl_arg args[] = {{str_from("collection"), str_from(name)}};
    const std::string title = str_translate(s.host, s.instance, "Unlock the collection {collection}", args);
    const std::string unlock_label = str_translate(s.host, s.instance, "Unlock");

    kbl_action action{};
    action.label = str_from(unlock_label);
    action.kind = KBL_ACTION_INVOKE;
    action.args = &UNLOCK_ID;
    action.arg_count = 1;

    kbl_item item{};
    item.key = str_from(UNLOCK_KEY);
    item.title = str_from(title);
    item.image = str_from(s.image);
    item.image_kind = s.image_kind;
    item.actions = &action;
    item.action_count = 1;
    s.host->push_items(s.instance, generation, &item, 1);
}

void push_entries(const pass_state &s, u64 generation, const std::vector<const pass_entry *> &entries) {
    const std::string copy_secret_label = str_translate(s.host, s.instance, "Copy secret");
    const std::string copy_username_label = str_translate(s.host, s.instance, "Copy username");

    // sized up front, items point into usernames and actions
    std::vector<kbl_str> usernames(entries.size());
    std::vector<kbl_action> actions(entries.size() * MAX_ENTRY_ACTIONS);
    std::vector<kbl_item> items(entries.size());

    for (std::size_t i = 0; i < entries.size(); ++i) {
        const pass_entry &entry = *entries[i];
        usernames[i] = str_from(entry.username);

        kbl_action *item_actions = &actions[i * MAX_ENTRY_ACTIONS];
        item_actions[0].label = str_from(copy_secret_label);
        item_actions[0].kind = KBL_ACTION_INVOKE;
        item_actions[0].args = &COPY_SECRET_ID;
        item_actions[0].arg_count = 1;

        item_actions[1].label = str_from(copy_username_label);
        item_actions[1].kind = KBL_ACTION_COPY;
        item_actions[1].args = &usernames[i];
        item_actions[1].arg_count = 1;

        kbl_item &item = items[i];
        item.key = str_from(entry.key);
        item.title = str_from(entry.title);
        item.subtitle = str_from(entry.username);
        item.image = str_from(s.image);
        item.image_kind = s.image_kind;
        item.actions = item_actions;
        item.action_count = entry.username.empty() ? 1 : 2;
    }

    s.host->push_items(s.instance, generation, items.data(), static_cast<u32>(items.size()));
}

void query_collection(const pass_state &s, u64 generation, std::string_view filter) {
    SecretService *service = nullptr;
    const auto service_guard = release_at_exit(service, g_object_unref);
    SecretCollection *collection = nullptr;
    const auto collection_guard = release_at_exit(collection, g_object_unref);

    if (!open_collection(s, generation, &service, &collection)) {
        return;
    }
    // a query never unlocks, which keeps prompts from opening while typing
    if (secret_collection_get_locked(collection)) {
        push_unlock_item(s, generation, collection);
        return;
    }

    GList *items = nullptr;
    const auto items_guard = release_at_exit(items, free_object_list);
    if (!load_items(s, generation, collection, &items)) {
        return;
    }

    std::vector<pass_entry> entries;
    for (GList *node = items; node != nullptr; node = node->next) {
        entries.push_back(entry_of(s, static_cast<SecretItem *>(node->data)));
    }
    pass_entries_sort(&entries);

    const u32 cap = s.host->item_cap(s.instance);
    std::vector<const pass_entry *> matched;
    for (const pass_entry &entry : entries) {
        if (matched.size() >= cap) {
            break;
        }
        const kbl_str fields[] = {str_from(entry.title), str_from(entry.username)};
        if (s.host->filter_match(str_from(filter), fields, 2)) {
            matched.push_back(&entry);
        }
    }

    if (!matched.empty()) {
        push_entries(s, generation, matched);
    }
}

void pass_query(void *state, u64 generation, const kbl_match *match) {
    pass_state &s = *static_cast<pass_state *>(state);
    s.generation = generation;
    s.host->set_layout(s.instance, generation, KBL_LAYOUT_LIST);

    const bool captured = match->capture_count > 1 && match->capture_set[1];
    const std::string_view filter = captured ? str_view(match->captures[1]) : std::string_view{};
    with_private_context([&s, generation, filter] {
        query_collection(s, generation, filter);
    });
}

enum class unlock_outcome {
    unlocked,
    dismissed,
    failed,
};

// requests an unlock of object, a collection or an item, and waits for the service's prompt
unlock_outcome unlock(const pass_state &s, SecretService *service, gpointer object) {
    GList *objects = g_list_append(nullptr, object);
    const auto objects_guard = release_at_exit(objects, g_list_free);
    GError *error = nullptr;
    const auto error_guard = release_at_exit(error, g_error_free);

    const gint count = secret_service_unlock_sync(service, objects, nullptr, nullptr, &error);
    if (error != nullptr) {
        fail(s, s.generation, "Unlocking failed", {}, error);
        return unlock_outcome::failed;
    }

    return count > 0 ? unlock_outcome::unlocked : unlock_outcome::dismissed;
}

u32 unlock_collection(const pass_state &s) {
    SecretService *service = nullptr;
    const auto service_guard = release_at_exit(service, g_object_unref);
    SecretCollection *collection = nullptr;
    const auto collection_guard = release_at_exit(collection, g_object_unref);

    if (!open_collection(s, s.generation, &service, &collection)) {
        return KBL_INVOKE_KEEP_RESULTS;
    }

    if (!secret_collection_get_locked(collection)) {
        return KBL_INVOKE_KEEP_SHOWN;
    }

    switch (unlock(s, service, collection)) {
        case unlock_outcome::unlocked:
            return KBL_INVOKE_KEEP_SHOWN;
        case unlock_outcome::dismissed:
            return KBL_INVOKE_KEEP_RESULTS;
        case unlock_outcome::failed:
            return KBL_INVOKE_KEEP_RESULTS;
        default:
            return KBL_INVOKE_KEEP_RESULTS;
    }
}

// hands the secret over as a sensitive copy. false after reporting why not
bool follow_up_secret(const pass_state &s, SecretItem *item) {
    GError *error = nullptr;
    const auto error_guard = release_at_exit(error, g_error_free);

    if (!secret_item_load_secret_sync(item, nullptr, &error)) {
        fail(s, s.generation, "Cannot retrieve the secret", {}, error);
        return false;
    }

    // the only copy the plugin holds, non-pageable inside libsecret
    SecretValue *value = secret_item_get_secret(item);
    const auto value_guard = release_at_exit(value, secret_value_unref);
    if (value == nullptr) {
        fail(s, s.generation, "Cannot retrieve the secret");
        return false;
    }

    gsize length = 0;
    const gchar *bytes = secret_value_get(value, &length);
    const std::string_view secret = bytes != nullptr ? std::string_view{bytes, length} : std::string_view{};
    if (!utf8_valid(secret)) {
        fail(s, s.generation, "The secret is not valid UTF-8");
        return false;
    }

    const std::string label = str_translate(s.host, s.instance, "Copy secret");
    const kbl_str arg = str_from(secret);
    kbl_action action{};
    action.label = str_from(label);
    action.kind = KBL_ACTION_COPY;
    action.flags = KBL_ACTION_SENSITIVE;
    action.args = &arg;
    action.arg_count = 1;
    s.host->follow_up(s.instance, &action); // copies the bytes
    return true;
}

u32 copy_secret(const pass_state &s, std::string_view key) {
    SecretService *service = nullptr;
    const auto service_guard = release_at_exit(service, g_object_unref);
    SecretCollection *collection = nullptr;
    const auto collection_guard = release_at_exit(collection, g_object_unref);
    GList *items = nullptr;
    const auto items_guard = release_at_exit(items, free_object_list);

    // looking the key up among the collection's items keeps every other collection out of reach
    if (!open_collection(s, s.generation, &service, &collection) || !load_items(s, s.generation, collection, &items)) {
        return KBL_INVOKE_KEEP_RESULTS;
    }

    SecretItem *item = nullptr;
    for (GList *node = items; node != nullptr && item == nullptr; node = node->next) {
        SecretItem *candidate = static_cast<SecretItem *>(node->data);
        if (object_path(candidate) == key) {
            item = candidate; // owned by items
        }
    }
    if (item == nullptr) {
        fail(s, s.generation, "The item no longer exists");
        return KBL_INVOKE_KEEP_RESULTS;
    }

    if (secret_item_get_locked(item)) {
        switch (unlock(s, service, item)) {
            case unlock_outcome::unlocked:
                break;
            case unlock_outcome::dismissed:
                return KBL_INVOKE_HIDE;
            case unlock_outcome::failed:
                return KBL_INVOKE_KEEP_RESULTS;
            default:
                return KBL_INVOKE_KEEP_RESULTS;
        }
    }

    return follow_up_secret(s, item) ? KBL_INVOKE_HIDE : KBL_INVOKE_KEEP_RESULTS;
}

u32 pass_invoke(void *state, kbl_str action_id, kbl_str item_key) {
    const pass_state &s = *static_cast<const pass_state *>(state);
    const std::string_view id = str_view(action_id);
    const std::string_view key = str_view(item_key);
    return with_private_context([&s, id, key]() -> u32 {
        if (id == str_view(UNLOCK_ID)) {
            return unlock_collection(s);
        }
        if (id == str_view(COPY_SECRET_ID)) {
            return copy_secret(s, key);
        }
        return KBL_INVOKE_HIDE;
    });
}

constexpr kbl_plugin PASS_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("pass");
    plugin.name = str_from("Passwords");
    plugin.description = str_from("Credentials from one Secret Service collection");
    plugin.create = pass_create;
    plugin.destroy = pass_destroy;
    plugin.query = pass_query;
    plugin.invoke = pass_invoke;
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &PASS_PLUGIN;
}
