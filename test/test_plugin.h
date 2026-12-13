#pragma once

#include "core/filter.h"
#include "core/i18n.h"
#include "core/plugin_abi.h"
#include "core/plugin_loader.h"
#include "core/results.h"
#include "core/str.h"
#include "core/types.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// what a bundled plugin pushed through the services of test_plugin_host
struct test_recorder final {
    std::string plugin; // the descriptor id, which is also the translation domain
    std::vector<std::pair<std::string, std::string>> settings;
    u32 item_cap = 100;
    std::vector<result_item> items;
    std::vector<std::string> diagnostics;
    std::vector<std::string> errors; // why the host would drop an item
};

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
        for (const auto &[name, value] : test_recorder_of(instance)->settings) {
            if (name == str_view(key) && index == 0) {
                *out = str_from(value);
                return true;
            }
        }
        return false;
    };
    host.item_cap = +[](kbl_instance *instance) {
        return test_recorder_of(instance)->item_cap;
    };
    host.is_canceled = +[](kbl_instance *, u64) {
        return false;
    };
    host.filter_match = filter_match;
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

// creates an instance, runs one query whose capture 1 is text or unset, and destroys it. the
// query itself is text
inline void test_run_plugin_query(test_recorder *rec, std::optional<std::string_view> text) {
    plugin_module module;
    const kbl_plugin *plugin = test_load_bundled_plugin(rec->plugin, &module);
    const kbl_host host = test_plugin_host();
    void *state = nullptr;
    REQUIRE(plugin->create(&host, test_instance_of(rec), &state));

    const std::string capture{text.value_or("")};
    const kbl_str captures[] = {str_from(capture), str_from(capture)};
    const bool capture_set[] = {true, text.has_value()};
    const kbl_match match{str_from(capture), 0, captures, capture_set, 2};
    plugin->query(state, 1, &match);
    plugin->destroy(state);

    CHECK(rec->errors.empty());
}
