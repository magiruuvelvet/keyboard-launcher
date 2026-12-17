#pragma once

#include "core/config.h"
#include "core/instance.h"
#include "core/plugin_abi.h"
#include "core/privileged.h"
#include "core/results.h"
#include "core/str.h"
#include "core/types.h"
#include "core/yaml_doc.h"
#include "plugins/builtin/builtin.h"

#include <fmt/format.h>

#include <atomic>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// the last instance the test plugin created and the generation of its latest query, for tests that
// call in from a thread of their own
inline std::atomic<kbl_instance *> test_privileged_instance{nullptr};
inline std::atomic<u64> test_privileged_generation{0};

// root "test": serves "test" and "test.<rest>" except "test.refuse". settings take only "ok" at
// the top, with any tree below it. a query pushes one item "p" titled "test <query>"
inline const privileged_plugin &test_privileged_plugin() {
    static constexpr std::string_view ROOTS[] = {"test"};
    static constexpr privileged_plugin PLUGIN = {
        ROOTS,
        +[](std::string_view value, privileged_texts *out, std::string *error) {
            if (value == "test.refuse") {
                *error = "refused";
                return false;
            }
            out->name = "Test";
            return true;
        },
        +[](const config_instance &instance, std::vector<config_diagnostic> *out) {
            kbl_yaml_node root{};
            if (!yaml_doc_node(instance.settings_doc.get(), 0, &root) || root.kind != KBL_YAML_MAPPING) {
                return;
            }
            for (u32 i = 0; i < root.count; ++i) {
                kbl_yaml_node entry{};
                if (yaml_doc_node(instance.settings_doc.get(), root.first_child + i, &entry) &&
                    str_view(entry.key) != "ok") {
                    out->push_back(
                        config_diagnostic{entry.line, fmt::format("settings: unknown key '{}'", str_view(entry.key))});
                }
            }
        },
        +[](kbl_instance *instance, const config_instance &, void **state) {
            test_privileged_instance.store(instance);
            *state = instance;
            return true;
        },
        +[](void *) {
        },
        +[](void *state, u64 generation, const privileged_match &match) {
            kbl_instance *instance = static_cast<kbl_instance *>(state);
            test_privileged_generation.store(generation);
            result_item item;
            item.key = "p";
            item.title = fmt::format("test {}", match.query);
            std::vector<result_item> items;
            items.push_back(std::move(item));
            instance_push(instance, generation, std::move(items));
        },
        nullptr,
        +[](void *, std::string_view, std::string_view) {
            return invoke_disposition::hide;
        },
        nullptr,
    };
    return PLUGIN;
}

// the test plugin and the real builtins
inline const std::vector<const privileged_plugin *> &test_privileged_table() {
    static const std::vector<const privileged_plugin *> table = {&test_privileged_plugin(), &builtin_plugin()};
    return table;
}
