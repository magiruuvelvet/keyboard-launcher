#include "core/paths.h"
#include "core/spawn.h"

#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <vector>

#include <poll.h>
#include <unistd.h>

namespace {

constexpr int TEST_TIMEOUT_MS = 10000;

} // namespace

TEST_CASE("spawn: PATH lookup, environment, working directory and descriptors", "[spawn]") {
    const test_scratch_dir scratch;
    int fds[2] = {-1, -1};
    REQUIRE(::pipe(fds) == 0);

    // the script outlives the marker, which keeps an inherited write end open past the check
    const std::vector<std::string> argv = {
        "sh", "-c", "printf %s \"$KBL_TEST\" > out.tmp && mv out.tmp out && sleep 2"};
    const std::vector<std::string> environment = {"PATH=/nonexistent:relative::/bin:/usr/bin", "KBL_TEST=value"};
    std::string error;
    const bool started = spawn_detached(argv, scratch.path, environment, &error);
    ::close(fds[1]);
    INFO(error);
    REQUIRE(started);

    const std::string out = paths_join(scratch.path, "out");
    REQUIRE(test_wait_for_file(out, TEST_TIMEOUT_MS));
    CHECK(test_read_file(out) == std::optional<std::string>{"value"});

    // end of file right away, since no write end survives in the child
    pollfd fd{fds[0], POLLIN, 0};
    REQUIRE(::poll(&fd, 1, 1000) == 1);
    char byte = 0;
    CHECK(::read(fds[0], &byte, 1) == 0);
    ::close(fds[0]);
}

TEST_CASE("spawn: a relative program path resolves against the working directory", "[spawn]") {
    const test_scratch_dir scratch;
    const std::string ran = paths_join(scratch.path, "ran");

    // the scratch directory may be mounted noexec, the system's sh is not
    const std::vector<std::string> argv = {"./bin/sh", "-c", ": > '" + ran + "'"};
    std::string error;
    const bool started = spawn_detached(argv, "/", {}, &error);
    INFO(error);
    REQUIRE(started);
    CHECK(test_wait_for_file(ran, TEST_TIMEOUT_MS));
}

TEST_CASE("spawn: failures before fork", "[spawn]") {
    const test_scratch_dir scratch;
    const std::string data = paths_join(scratch.path, "data");
    test_write_file(data, "x");
    const std::vector<std::string> path_env = {"PATH=/bin:/usr/bin"};
    std::string error;

    CHECK_FALSE(spawn_detached({}, scratch.path, path_env, &error));
    CHECK(error == "cannot start a process without a program");

    CHECK_FALSE(spawn_detached(std::vector<std::string>{"kbl-no-such-program"}, scratch.path, path_env, &error));
    CHECK(error == "cannot start kbl-no-such-program: not found in PATH");

    CHECK_FALSE(spawn_detached(std::vector<std::string>{data}, scratch.path, path_env, &error));
    CHECK(error == "cannot start " + data + ": not an executable file");

    // resolved against cwd only, never against PATH or the host's working directory
    CHECK_FALSE(spawn_detached(std::vector<std::string>{"./bin/sh"}, scratch.path, path_env, &error));
    CHECK(error == "cannot start " + scratch.path + "/./bin/sh: not an executable file");

    CHECK_FALSE(spawn_detached(std::vector<std::string>{"sh"}, "relative", path_env, &error));
    CHECK(error == "cannot start sh: relative is not an absolute path");

    const std::string missing = paths_join(scratch.path, "missing");
    CHECK_FALSE(spawn_detached(std::vector<std::string>{"sh"}, missing, path_env, &error));
    CHECK(error == "cannot start sh: " + missing + " is not a directory");
}
