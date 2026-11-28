#include "core/paths.h"
#include "core/types.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <cstdlib>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

namespace {

path_inputs home_only() {
    path_inputs in;
    in.home = "/home/u";
    in.uid = 1000;
    return in;
}

bool exists(const std::string &path) {
    struct stat st{};
    return ::lstat(path.c_str(), &st) == 0;
}

u32 mode_of(const std::string &path) {
    struct stat st{};
    REQUIRE(::lstat(path.c_str(), &st) == 0);
    return static_cast<u32>(st.st_mode & 0777);
}

void touch(const std::string &path) {
    std::FILE *file = std::fopen(path.c_str(), "w");
    REQUIRE(file != nullptr);
    std::fclose(file);
}

// a fresh directory under TMPDIR, removed with its contents on scope exit
struct scratch_dir final {
    std::string path;

    explicit scratch_dir() {
        const char *tmp = std::getenv("TMPDIR");
        std::string pattern = paths_join(tmp != nullptr && tmp[0] == '/' ? tmp : "/tmp", "kbl-test-XXXXXX");
        REQUIRE(::mkdtemp(pattern.data()) != nullptr);
        this->path = pattern;
    }

    ~scratch_dir() {
        std::string error;
        paths_remove_tree(this->path, &error);
    }

    scratch_dir(const scratch_dir &) = delete;
    scratch_dir &operator=(const scratch_dir &) = delete;
};

} // namespace

TEST_CASE("paths: fallbacks without XDG variables", "[paths]") {
    host_paths p;
    std::string error;
    REQUIRE(paths_resolve(home_only(), &p, &error));
    CHECK(p.home == "/home/u");
    CHECK(p.runtime_dir == "/tmp/keyboard-launcher-1000");
    CHECK(p.config_dir == "/home/u/.config/keyboard-launcher");
    CHECK(p.config_file == "/home/u/.config/keyboard-launcher/config.yaml");
    CHECK(p.temporary_root == "/tmp/keyboard-launcher-1000");
    CHECK(p.instances_dir == "/tmp/keyboard-launcher-1000/instances");
    CHECK(p.cache_root == "/home/u/.cache/keyboard-launcher");
    CHECK(paths_temporary_dir(p, "videos") == "/tmp/keyboard-launcher-1000/instances/videos");
    CHECK(paths_persistent_dir(p, "videos") == "/home/u/.cache/keyboard-launcher/videos");
}

TEST_CASE("paths: XDG variables and TMPDIR", "[paths]") {
    path_inputs in = home_only();
    in.home = "/home/u/";
    in.xdg_runtime_dir = "/run/user/1000/";
    in.xdg_config_home = "/cfg";
    in.xdg_cache_home = "/cache//";
    in.tmpdir = "/var/tmp";
    host_paths p;
    std::string error;
    REQUIRE(paths_resolve(in, &p, &error));
    CHECK(p.home == "/home/u");
    CHECK(p.runtime_dir == "/run/user/1000/keyboard-launcher");
    CHECK(p.config_file == "/cfg/keyboard-launcher/config.yaml");
    CHECK(p.temporary_root == "/var/tmp/keyboard-launcher-1000");
    CHECK(p.cache_root == "/cache/keyboard-launcher");
}

TEST_CASE("paths: relative values count as unset", "[paths]") {
    path_inputs in = home_only();
    in.xdg_runtime_dir = "run";
    in.xdg_config_home = "cfg";
    in.xdg_cache_home = "./cache";
    in.tmpdir = "tmp";
    host_paths p;
    std::string error;
    REQUIRE(paths_resolve(in, &p, &error));
    CHECK(p.runtime_dir == "/tmp/keyboard-launcher-1000");
    CHECK(p.config_dir == "/home/u/.config/keyboard-launcher");
    CHECK(p.temporary_root == "/tmp/keyboard-launcher-1000");
    CHECK(p.cache_root == "/home/u/.cache/keyboard-launcher");
}

TEST_CASE("paths: home must be absolute", "[paths]") {
    path_inputs in = home_only();
    host_paths p;
    std::string error;
    in.home = "";
    CHECK_FALSE(paths_resolve(in, &p, &error));
    in.home = "home/u";
    CHECK_FALSE(paths_resolve(in, &p, &error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("paths: home expansion", "[paths]") {
    CHECK(paths_expand_home("~", "/home/u") == "/home/u");
    CHECK(paths_expand_home("~/Videos", "/home/u") == "/home/u/Videos");
    CHECK(paths_expand_home("~/x", "/") == "/x");
    CHECK(paths_expand_home("~other/x", "/home/u") == "~other/x");
    CHECK(paths_expand_home("/abs/~/x", "/home/u") == "/abs/~/x");
    CHECK(paths_expand_home("rel", "/home/u") == "rel");
    CHECK(paths_expand_home("", "/home/u").empty());
}

TEST_CASE("paths: private root checks", "[paths]") {
    const scratch_dir scratch;
    std::string error;

    const std::string root = paths_join(scratch.path, "root");
    REQUIRE(paths_prepare_private_root(root, &error));
    CHECK(mode_of(root) == 0700);
    CHECK(paths_prepare_private_root(root, &error));

    const std::string link = paths_join(scratch.path, "link");
    REQUIRE(::symlink(root.c_str(), link.c_str()) == 0);
    CHECK_FALSE(paths_prepare_private_root(link, &error));

    const std::string open = paths_join(scratch.path, "open");
    REQUIRE(::mkdir(open.c_str(), 0700) == 0);
    REQUIRE(::chmod(open.c_str(), 0750) == 0);
    CHECK_FALSE(paths_prepare_private_root(open, &error));

    const std::string file = paths_join(scratch.path, "file");
    touch(file);
    CHECK_FALSE(paths_prepare_private_root(file, &error));
}

TEST_CASE("paths: nested creation and removal", "[paths]") {
    const scratch_dir scratch;
    std::string error;

    const std::string nested = paths_join(scratch.path, "a/b/c");
    REQUIRE(paths_make_dirs(nested, &error));
    CHECK(mode_of(nested) == 0700);
    CHECK(paths_make_dirs(nested, &error));

    const std::string file = paths_join(scratch.path, "a/b/file");
    touch(file);
    CHECK_FALSE(paths_make_dirs(paths_join(file, "d"), &error));

    // the symlink goes, its target stays
    const std::string outside = paths_join(scratch.path, "outside");
    REQUIRE(paths_make_dirs(outside, &error));
    touch(paths_join(outside, "keep"));
    REQUIRE(::symlink(outside.c_str(), paths_join(nested, "link").c_str()) == 0);

    const std::string tree = paths_join(scratch.path, "a");
    REQUIRE(paths_remove_tree(tree, &error));
    CHECK_FALSE(exists(tree));
    CHECK(exists(paths_join(outside, "keep")));
    CHECK(paths_remove_tree(tree, &error));
}
