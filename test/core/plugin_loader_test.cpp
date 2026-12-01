#include "core/paths.h"
#include "core/plugin_abi.h"
#include "core/plugin_loader.h"
#include "core/str.h"
#include "core/types.h"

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

// the error of a rejected descriptor
std::string rejection(const kbl_plugin &plugin) {
    plugin_info info;
    std::string error;
    CHECK_FALSE(plugin_read_descriptor(&plugin, &info, &error));
    return error;
}

} // namespace

TEST_CASE("plugin loader: descriptor strings are copied", "[plugin_loader]") {
    const kbl_plugin plugin = make_descriptor();
    plugin_info info;
    std::string error;
    REQUIRE(plugin_read_descriptor(&plugin, &info, &error));
    CHECK(info.id == "probe");
    CHECK(info.name == "Probe");
    CHECK(info.description == "Checks descriptors");
}

TEST_CASE("plugin loader: absent strings and visible are optional", "[plugin_loader]") {
    kbl_plugin plugin = make_descriptor();
    plugin.name = kbl_str{nullptr, 0};
    plugin.description = kbl_str{"", 0};
    plugin_info info;
    info.name = "stale";
    std::string error;
    REQUIRE(plugin_read_descriptor(&plugin, &info, &error));
    CHECK(info.name.empty());
    CHECK(info.description.empty());
}

TEST_CASE("plugin loader: descriptor rejections", "[plugin_loader]") {
    kbl_plugin plugin = make_descriptor();

    SECTION("no descriptor") {
        plugin_info info;
        std::string error;
        CHECK_FALSE(plugin_read_descriptor(nullptr, &info, &error));
        CHECK(error == "the entry point returned no descriptor");
    }
    SECTION("ABI version") {
        plugin.abi_version = KBL_ABI_VERSION + 1;
        CHECK(rejection(plugin) == "ABI version 2, the host requires 1");
    }
    SECTION("create") {
        plugin.create = nullptr;
        CHECK(rejection(plugin) == "descriptor has no create function");
    }
    SECTION("destroy") {
        plugin.destroy = nullptr;
        CHECK(rejection(plugin) == "descriptor has no destroy function");
    }
    SECTION("query") {
        plugin.query = nullptr;
        CHECK(rejection(plugin) == "descriptor has no query function");
    }
    SECTION("invoke") {
        plugin.invoke = nullptr;
        CHECK(rejection(plugin) == "descriptor has no invoke function");
    }
    SECTION("null string with a length") {
        plugin.id = kbl_str{nullptr, 3};
        CHECK(rejection(plugin) == "descriptor id is null with length 3");
    }
    SECTION("string over the limit") {
        const std::string long_name(KBL_MAX_STR_LEN + 1, 'a');
        plugin.name = str_from(long_name);
        CHECK(rejection(plugin) == "descriptor name is 65537 bytes long, the limit is 65536");
    }
    SECTION("invalid UTF-8") {
        plugin.description = str_from("\xC0\xAF");
        CHECK(rejection(plugin) == "descriptor description is not valid UTF-8");
    }
}

TEST_CASE("plugin loader: loads a library", "[plugin_loader]") {
    const std::vector<std::string> dirs{FIXTURE_DIR};
    plugin_module module;
    std::string error;
    REQUIRE(plugin_load(dirs, "fixture-valid", &module, &error));
    CHECK(module.library != nullptr);
    CHECK(module.path == fixture_path("fixture-valid"));
    CHECK(module.info.id == "fixture");
    CHECK(module.info.name == "Fixture");
    CHECK(module.info.description == "Loader test library");

    REQUIRE(module.descriptor != nullptr);
    void *state = &module;
    REQUIRE(module.descriptor->create(nullptr, nullptr, &state));
    CHECK(state == nullptr);
    module.descriptor->destroy(state);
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
        CHECK(module.library == nullptr);
        CHECK(module.path.empty());
    }
}

TEST_CASE("plugin loader: load failures", "[plugin_loader]") {
    const std::vector<std::string> dirs{FIXTURE_DIR};
    plugin_module module;
    std::string error;

    SECTION("missing library") {
        CHECK_FALSE(plugin_load(dirs, "fixture-none", &module, &error));
        CHECK(error == plugin_file_name("fixture-none") + " not found in plugin_paths");
    }
    SECTION("no search directories") {
        CHECK_FALSE(plugin_load({}, "fixture-valid", &module, &error));
        CHECK(error == plugin_file_name("fixture-valid") + " not found in plugin_paths");
    }
    SECTION("mismatched ABI version") {
        CHECK_FALSE(plugin_load(dirs, "fixture-abi", &module, &error));
        CHECK(error == fixture_path("fixture-abi") + ": ABI version 2, the host requires 1");
    }
    SECTION("no entry symbol") {
        CHECK_FALSE(plugin_load(dirs, "fixture-no_entry", &module, &error));
        CHECK_THAT(error, StartsWith(fixture_path("fixture-no_entry") + ": "));
        CHECK_THAT(error, ContainsSubstring(KBL_PLUGIN_ENTRY_SYMBOL));
    }
    CHECK(module.library == nullptr);
    CHECK(module.descriptor == nullptr);
}
