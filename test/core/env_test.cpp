#include "core/env.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <unistd.h>

namespace {

bool contains(const std::vector<std::string> &entries, const std::string &entry) {
    return std::find(entries.begin(), entries.end(), entry) != entries.end();
}

} // namespace

TEST_CASE("env: child entries restore originals", "[env]") {
    env_snapshot snapshot;
    snapshot.originals.push_back(env_original{"QT_QPA_PLATFORM", "wayland", true});
    snapshot.originals.push_back(env_original{"FORCED", "", false});

    const char *const environ_list[] = {
        "HOME=/home/u",
        "QT_QPA_PLATFORM=xcb",
        "FORCED=1",
        "MALFORMED",
        "FORCED_NOT=2",
        "EMPTY=",
        nullptr,
    };
    const std::vector<std::string> entries = env_child_entries(snapshot, environ_list);
    CHECK(entries == std::vector<std::string>{"HOME=/home/u", "FORCED_NOT=2", "EMPTY=", "QT_QPA_PLATFORM=wayland"});
}

TEST_CASE("env: empty snapshot passes the environment through", "[env]") {
    const char *const environ_list[] = {"A=1", "B=2", nullptr};
    CHECK(env_child_entries(env_snapshot{}, environ_list) == std::vector<std::string>{"A=1", "B=2"});
}

TEST_CASE("env: entry lookup", "[env]") {
    const std::vector<std::string> entries = {"PATHX=1", "PATH=", "PATH=/bin"};
    CHECK(env_entry_value(entries, "PATH") == std::optional<std::string_view>{""});
    CHECK(env_entry_value(entries, "PATHX") == std::optional<std::string_view>{"1"});
    CHECK_FALSE(env_entry_value(entries, "PAT").has_value());
}

TEST_CASE("env: override keeps the first original", "[env]") {
    const char *name = "KBL_ENV_TEST_VARIABLE";
    REQUIRE(::unsetenv(name) == 0);

    env_snapshot snapshot;
    REQUIRE(env_override(&snapshot, name, "first"));
    REQUIRE(env_override(&snapshot, name, "second"));
    REQUIRE(snapshot.originals.size() == 1);
    CHECK_FALSE(snapshot.originals[0].was_set);
    CHECK(std::string{std::getenv(name)} == "second");

    const std::vector<std::string> child = env_child_environment(snapshot);
    CHECK_FALSE(contains(child, "KBL_ENV_TEST_VARIABLE=second"));

    REQUIRE(::setenv(name, "user", 1) == 0);
    env_snapshot restored;
    REQUIRE(env_override(&restored, name, "forced"));
    CHECK(contains(env_child_environment(restored), "KBL_ENV_TEST_VARIABLE=user"));

    REQUIRE(::unsetenv(name) == 0);
}
