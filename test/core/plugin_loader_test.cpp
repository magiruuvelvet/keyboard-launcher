#include "core/paths.h"
#include "core/plugin_loader.h"
#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"

#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>
#include <string_view>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::StartsWith;

namespace {

const std::string FIXTURE_DIR = KBD_LAUNCHER_TEST_PLUGIN_DIR;

std::string fixture_path(std::string_view base_name) {
    return paths_join(FIXTURE_DIR, plugin_file_name(base_name));
}

kbl_plugin make_descriptor() {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("probe");
    plugin.name = str_from("Probe");
    plugin.description = str_from("Checks descriptors");
    plugin.create = +[](const kbl_host *, kbl_instance *, void **state) -> bool {
        *state = nullptr;
        return true;
    };
    plugin.destroy = +[](void *) {
    };
    plugin.query = +[](void *, u64, const kbl_match *) {
    };
    plugin.invoke = +[](void *, kbl_str, kbl_str) -> u32 {
        return KBL_INVOKE_HIDE;
    };
    return plugin;
}

bool descriptor_rejected(const kbl_plugin *plugin) {
    plugin_info info;
    std::string error;
    return !plugin_read_descriptor(plugin, &info, &error) && !error.empty();
}

} // namespace

TEST_CASE("plugin loader: descriptor rejections", "[plugin_loader]") {
    kbl_plugin plugin = make_descriptor();

    SECTION("no descriptor") {
        CHECK(descriptor_rejected(nullptr));
    }
    SECTION("create") {
        plugin.create = nullptr;
        CHECK(descriptor_rejected(&plugin));
    }
    SECTION("destroy") {
        plugin.destroy = nullptr;
        CHECK(descriptor_rejected(&plugin));
    }
    SECTION("query") {
        plugin.query = nullptr;
        CHECK(descriptor_rejected(&plugin));
    }
    SECTION("invoke") {
        plugin.invoke = nullptr;
        CHECK(descriptor_rejected(&plugin));
    }
    SECTION("null string with a length") {
        plugin.id = kbl_str{nullptr, 3};
        CHECK(descriptor_rejected(&plugin));
    }
    SECTION("string over the limit") {
        const std::string long_name(KBL_MAX_STR_LEN + 1, 'a');
        plugin.name = str_from(long_name);
        CHECK(descriptor_rejected(&plugin));
    }
    SECTION("invalid UTF-8") {
        plugin.description = str_from("\xC0\xAF");
        CHECK(descriptor_rejected(&plugin));
    }
}

TEST_CASE("plugin loader: loads a library", "[plugin_loader]") {
    const std::vector<std::string> dirs{FIXTURE_DIR};
    plugin_module module;
    std::string error;
    REQUIRE(plugin_load(dirs, "fixture-valid", &module, &error));
    CHECK(module.path == fixture_path("fixture-valid"));
    CHECK(module.info.id == "fixture");
    CHECK(module.info.name == "Fixture");
    CHECK(module.info.description == "Loader test library");
}

TEST_CASE("plugin loader: search order", "[plugin_loader]") {
    const test_scratch_dir scratch;
    plugin_module module;
    std::string error;

    SECTION("a directory without the file is skipped") {
        const std::vector<std::string> dirs{scratch.path, paths_join(scratch.path, "missing"), FIXTURE_DIR};
        REQUIRE(plugin_load(dirs, "fixture-valid", &module, &error));
        CHECK(module.path == fixture_path("fixture-valid"));
    }
    SECTION("the first file found ends the search, even when it fails to load") {
        const std::string broken = paths_join(scratch.path, plugin_file_name("fixture-valid"));
        test_write_file(broken, "not a shared object");
        const std::vector<std::string> dirs{scratch.path, FIXTURE_DIR};
        CHECK_FALSE(plugin_load(dirs, "fixture-valid", &module, &error));
        CHECK_THAT(error, StartsWith(broken + ": "));
    }
}

TEST_CASE("plugin loader: load failures", "[plugin_loader]") {
    const std::vector<std::string> dirs{FIXTURE_DIR};
    plugin_module module;
    std::string error;

    SECTION("missing library") {
        CHECK_FALSE(plugin_load(dirs, "fixture-none", &module, &error));
        CHECK_THAT(error, ContainsSubstring(plugin_file_name("fixture-none")));
    }
    SECTION("no entry symbol") {
        CHECK_FALSE(plugin_load(dirs, "fixture-no_entry", &module, &error));
        CHECK_THAT(error, StartsWith(fixture_path("fixture-no_entry") + ": "));
        CHECK_THAT(error, ContainsSubstring(KBL_PLUGIN_ENTRY_SYMBOL));
    }
}
