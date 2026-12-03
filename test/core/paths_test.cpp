#include "core/paths.h"
#include "core/types.h"
#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>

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
    test_write_file(path, "");
}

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
    CHECK(p.lock_file == "/run/user/1000/keyboard-launcher/lock");
    CHECK(p.socket_file == "/run/user/1000/keyboard-launcher/socket");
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
    const test_scratch_dir scratch;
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
    const test_scratch_dir scratch;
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
    REQUIRE(paths_remove_tree(scratch.path, tree, &error));
    CHECK_FALSE(exists(tree));
    CHECK(exists(paths_join(outside, "keep")));
    CHECK(paths_remove_tree(scratch.path, tree, &error));
}

// every probe targets a directory inside the scratch directory, which bounds the damage of a
// broken check to it
TEST_CASE("paths: tree removal stays strictly inside its base", "[paths]") {
    const test_scratch_dir scratch;
    std::string error;

    const std::string base = paths_join(scratch.path, "base");
    const std::string victim = paths_join(scratch.path, "victim");
    REQUIRE(paths_make_dirs(paths_join(base, "tree/sub"), &error));
    REQUIRE(paths_make_dirs(paths_join(victim, "sub"), &error));
    touch(paths_join(victim, "keep"));

    SECTION("the base itself") {
        CHECK_FALSE(paths_remove_tree(base, base, &error));
        CHECK(error == "refusing to remove " + base + ": not inside " + base);
        CHECK_FALSE(paths_remove_tree(base, base + "/", &error));
        CHECK(exists(paths_join(base, "tree")));
    }
    SECTION("a last component of . or ..") {
        CHECK_FALSE(paths_remove_tree(base, paths_join(base, "tree/."), &error));
        CHECK_FALSE(paths_remove_tree(base, paths_join(base, "tree/sub/.."), &error));
        CHECK(exists(paths_join(base, "tree/sub")));
    }
    SECTION("an escape through ..") {
        CHECK_FALSE(paths_remove_tree(base, paths_join(base, "../victim"), &error));
        CHECK_FALSE(paths_remove_tree(base, paths_join(base, "tree/../../victim/sub"), &error));
        CHECK(exists(paths_join(victim, "sub")));
    }
    SECTION("a sibling sharing the base as a name prefix") {
        const std::string sibling = base + "-sibling";
        REQUIRE(paths_make_dirs(sibling, &error));
        CHECK_FALSE(paths_remove_tree(base, sibling, &error));
        CHECK(exists(sibling));
    }
    SECTION("a symlinked parent pointing outside") {
        const std::string link = paths_join(base, "link");
        REQUIRE(::symlink(victim.c_str(), link.c_str()) == 0);
        CHECK_FALSE(paths_remove_tree(base, paths_join(link, "sub"), &error));
        CHECK(exists(paths_join(victim, "sub")));
    }
    SECTION("a symlink as the target goes, its outside target stays") {
        const std::string link = paths_join(base, "link");
        REQUIRE(::symlink(victim.c_str(), link.c_str()) == 0);
        REQUIRE(paths_remove_tree(base, link, &error));
        CHECK_FALSE(exists(link));
        CHECK(exists(paths_join(victim, "keep")));
    }
    SECTION("a symlinked base resolves to the same tree") {
        const std::string alias = paths_join(scratch.path, "alias");
        REQUIRE(::symlink(base.c_str(), alias.c_str()) == 0);
        REQUIRE(paths_remove_tree(alias, paths_join(base, "tree"), &error));
        CHECK_FALSE(exists(paths_join(base, "tree")));
    }
    SECTION("missing paths are nothing to remove") {
        CHECK(paths_remove_tree(base, paths_join(base, "none"), &error));
        CHECK(paths_remove_tree(base, paths_join(base, "none/deeper"), &error));
        CHECK(paths_remove_tree(paths_join(scratch.path, "no-base"), paths_join(scratch.path, "no-base/x"), &error));
    }
    CHECK(exists(paths_join(victim, "keep")));
}
