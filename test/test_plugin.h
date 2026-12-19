#pragma once

#include "core/filter.h"
#include "core/i18n.h"
#include "core/paths.h"
#include "core/plugin_loader.h"
#include "core/results.h"
#include "core/str.h"
#include "core/types.h"
#include "core/yaml_doc.h"
#include "plugin_abi.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// what a bundled plugin pushed through the services of test_plugin_host
struct test_recorder final {
    std::string plugin; // the descriptor id, which is also the translation domain
    // a key given several times is a list, in order
    std::vector<std::pair<std::string, std::string>> settings;
    std::vector<std::string> empty_lists; // keys set to [], absent from settings
    std::vector<std::string> languages;   // canonical tags, as the host resolves them
    u32 item_cap = 100;
    std::string private_dir;
    std::string config_dir = "/config";
    std::string home = "/home/user";
    std::optional<section_layout> layout;
    std::vector<result_item> items;
    std::vector<std::string> diagnostics;
    std::vector<std::string> errors; // why the host would drop an item
    std::vector<result_action> follow_ups;
    std::vector<image_update> images; // guarded by test_recorder_mutex, plugin threads add to it
};

// set image is the only service the plugins call from their own threads
inline std::mutex test_recorder_mutex;

inline std::vector<image_update> test_recorded_images(const test_recorder &rec) {
    const std::lock_guard<std::mutex> lock{test_recorder_mutex};
    return rec.images;
}

// the instance token is the test's recorder, which the plugin passes back without dereferencing
inline test_recorder *test_recorder_of(kbl_instance *instance) {
    return reinterpret_cast<test_recorder *>(instance);
}

inline kbl_instance *test_instance_of(test_recorder *rec) {
    return reinterpret_cast<kbl_instance *>(rec);
}

// the services the plugins call. settings hold scalars only, translate follows the host's contract
// without catalogs
inline kbl_host test_plugin_host() {
    kbl_host host{};
    host.log = +[](kbl_instance *, kbl_str) {
    };
    // std::string keeps the NUL the host guarantees
    host.setting = +[](kbl_instance *instance, kbl_str key, u32 index, kbl_str *out) {
        u32 seen = 0;
        for (const auto &[name, value] : test_recorder_of(instance)->settings) {
            if (name == str_view(key) && seen++ == index) {
                *out = str_from(value);
                return true;
            }
        }
        return false;
    };
    host.setting_count = +[](kbl_instance *instance, kbl_str key, u32 *count) {
        const test_recorder &rec = *test_recorder_of(instance);
        u32 seen = 0;
        for (const auto &[name, value] : rec.settings) {
            seen += name == str_view(key) ? 1 : 0;
        }
        *count = seen;
        return seen > 0 ||
               std::find(rec.empty_lists.begin(), rec.empty_lists.end(), str_view(key)) != rec.empty_lists.end();
    };
    host.language = +[](kbl_instance *instance, u32 index, kbl_str *out) {
        const std::vector<std::string> &languages = test_recorder_of(instance)->languages;
        if (index >= languages.size()) {
            return false;
        }
        *out = str_from(languages[index]);
        return true;
    };
    host.item_cap = +[](kbl_instance *instance) {
        return test_recorder_of(instance)->item_cap;
    };
    host.private_dir = +[](kbl_instance *instance) {
        return str_from(test_recorder_of(instance)->private_dir);
    };
    host.config_dir = +[](kbl_instance *instance) {
        return str_from(test_recorder_of(instance)->config_dir);
    };
    host.expand_path = +[](kbl_instance *instance, kbl_str path, char *out, std::size_t capacity) -> std::size_t {
        const std::string result = paths_expand_home(str_view(path), test_recorder_of(instance)->home);
        if (out != nullptr && capacity > result.size()) {
            std::memcpy(out, result.data(), result.size() + 1);
        }
        return result.size();
    };
    host.set_layout = +[](kbl_instance *instance, u64, u32 layout) {
        section_layout value = section_layout::list;
        if (results_layout(layout, &value)) {
            test_recorder_of(instance)->layout = value;
        }
    };
    host.set_image = +[](kbl_instance *instance, u64, kbl_str key, u32 kind, kbl_str ref) {
        image_update update;
        update.key = str_view(key);
        std::string error;
        // Catch2 assertions are not thread-safe. an image without a kind carries the error instead
        if (!results_copy_image(kind, ref, &update.image, &error)) {
            update.image = item_image{image_kind::none, error};
        }
        const std::lock_guard<std::mutex> lock{test_recorder_mutex};
        test_recorder_of(instance)->images.push_back(std::move(update));
    };
    host.follow_up = +[](kbl_instance *instance, const kbl_action *action) {
        result_action copied;
        std::string error;
        REQUIRE(results_copy_action(*action, &copied, &error));
        test_recorder_of(instance)->follow_ups.push_back(std::move(copied));
    };
    host.is_canceled = +[](kbl_instance *, u64) {
        return false;
    };
    // generations are never canceled, which leaves nothing to wait for
    host.wait = +[](kbl_instance *, u64, u32) {
        return true;
    };
    host.yaml_load = +[](kbl_instance *instance, kbl_str path, kbl_yaml_error *error) {
        const std::string_view text = str_view(path);
        const std::string resolved =
            text.starts_with('/') ? std::string{text} : str_path_join(test_recorder_of(instance)->config_dir, text);
        config_diagnostic failure;
        kbl_yaml_doc *doc = yaml_doc_load(resolved, &failure);
        if (doc == nullptr) {
            yaml_doc_error(failure, error);
        }
        return doc;
    };
    host.yaml_node = yaml_doc_node;
    host.yaml_free = +[](kbl_instance *, kbl_yaml_doc *doc) {
        yaml_doc_free(doc);
    };
    host.filter_match = filter_match;
    host.filter_rank = filter_rank;
    host.push_items = +[](kbl_instance *instance, u64, const kbl_item *items, u32 count) {
        for (u32 i = 0; i < count; ++i) {
            result_item item;
            std::string error;
            if (results_copy_item(items[i], &item, &error)) {
                test_recorder_of(instance)->items.push_back(std::move(item));
            } else {
                test_recorder_of(instance)->errors.push_back(std::move(error));
            }
        }
    };
    host.diagnostic = +[](kbl_instance *instance, u64, kbl_str message) {
        test_recorder_of(instance)->diagnostics.emplace_back(str_view(message));
    };
    host.translate =
        +[](kbl_instance *instance, const kbl_message *message, char *out, std::size_t capacity) -> std::size_t {
        std::vector<i18n_arg> args;
        for (u32 i = 0; i < message->arg_count; ++i) {
            args.push_back(i18n_arg{str_view(message->args[i].name), str_view(message->args[i].value)});
        }
        i18n_message copied;
        copied.context = str_view(message->context);
        copied.singular = str_view(message->singular);
        copied.plural = str_view(message->plural);
        copied.count = message->count;
        copied.args = args;
        std::string result;
        if (!i18n_translate(test_recorder_of(instance)->plugin, copied, &result)) {
            result.clear();
        }
        if (out != nullptr && capacity > result.size()) {
            std::memcpy(out, result.data(), result.size() + 1);
        }
        return result.size();
    };
    return host;
}

inline const kbl_plugin *test_load_bundled_plugin(std::string_view id, plugin_module *module) {
    const std::vector<std::string> dirs{KBD_LAUNCHER_TEST_BUNDLED_PLUGIN_DIR};
    std::string error;
    REQUIRE(plugin_load(dirs, id, module, &error));
    return module->descriptor;
}

// true when create refuses the recorder's settings. an instance that was created anyway is destroyed
inline bool test_plugin_create_fails(test_recorder *rec) {
    plugin_module module;
    const kbl_plugin *plugin = test_load_bundled_plugin(rec->plugin, &module);
    const kbl_host host = test_plugin_host();
    void *state = nullptr;
    const bool created = plugin->create(&host, test_instance_of(rec), &state);
    if (created) {
        plugin->destroy(state);
    }
    return !created;
}

// an instance of the recorder's plugin, created at once and destroyed on scope exit unless
// test_session_destroy came first
struct test_plugin_session final {
    test_recorder *rec;
    plugin_module module;
    kbl_host host;
    const kbl_plugin *plugin = nullptr;
    void *state = nullptr;

    explicit test_plugin_session(test_recorder *r) : rec(r), host(test_plugin_host()) {
        this->plugin = test_load_bundled_plugin(r->plugin, &this->module);
        REQUIRE(this->plugin->create(&this->host, test_instance_of(r), &this->state));
    }

    ~test_plugin_session() {
        if (this->state != nullptr) {
            this->plugin->destroy(this->state);
        }
    }

    test_plugin_session(const test_plugin_session &) = delete;
    test_plugin_session &operator=(const test_plugin_session &) = delete;
};

// joins every plugin thread, after which the recorder is complete
inline void test_session_destroy(test_plugin_session *session) {
    if (session->state != nullptr) {
        session->plugin->destroy(session->state);
        session->state = nullptr;
    }
}

// one query of generation 1 whose capture 1 is capture or unset
inline void test_session_match(
    test_plugin_session *session, std::string_view query, std::optional<std::string_view> capture) {
    const std::string full{query};
    const std::string group{capture.value_or("")};
    const kbl_str captures[] = {str_from(full), str_from(group)};
    const bool capture_set[] = {true, capture.has_value()};
    const kbl_match match{str_from(full), 0, captures, capture_set, 2};
    session->plugin->query(session->state, 1, &match);
    CHECK(session->rec->errors.empty());
}

// one query of generation 1 whose capture 1 is text or unset. the query itself is text
inline void test_session_query(test_plugin_session *session, std::optional<std::string_view> text) {
    test_session_match(session, text.value_or(""), text);
}

// creates an instance, runs one query as test_session_query does, and destroys it
inline void test_run_plugin_query(test_recorder *rec, std::optional<std::string_view> text) {
    test_plugin_session session{rec};
    test_session_query(&session, text);
}

// creates an instance, runs one query as test_session_match does, and destroys it
inline void test_run_plugin_match(test_recorder *rec, std::string_view query, std::optional<std::string_view> capture) {
    test_plugin_session session{rec};
    test_session_match(&session, query, capture);
}
