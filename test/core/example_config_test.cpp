#include "core/config.h"
#include "core/example_config.h"
#include "core/plugin_loader.h"
#include "core/privileged.h"
#include "plugins/builtin/builtin.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

TEST_CASE("example config: a valid configuration whose plugins are all part of the build", "[example_config]") {
    config cfg;
    std::vector<config_diagnostic> diagnostics;
    const privileged_plugin *const privileged[] = {&builtin_plugin()};
    REQUIRE(config_parse(example_config_text(), "/home/u", privileged, &cfg, &diagnostics));
    REQUIRE(config_validate(cfg, privileged, &diagnostics));
    CHECK(diagnostics.empty());

    for (const config_instance &instance : cfg.instances) {
        if (privileged_find(privileged, instance.plugin) != nullptr) {
            continue;
        }
#ifdef KBD_LAUNCHER_TEST_BUNDLED_PLUGIN_DIR
        const std::vector<std::string> dirs{KBD_LAUNCHER_TEST_BUNDLED_PLUGIN_DIR};
        plugin_module module;
        std::string error;
        CHECK(plugin_load(dirs, instance.plugin, &module, &error));
#else
        FAIL("instance " << instance.name << " lists a plugin, but the build has no bundled plugin");
#endif
    }
}
