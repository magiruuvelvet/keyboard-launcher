#pragma once

#include "core/types.h"

#include <string>
#include <string_view>

// raw process inputs. empty means unset
struct path_inputs final {
    std::string home;
    std::string xdg_runtime_dir;
    std::string xdg_config_home;
    std::string xdg_cache_home;
    std::string tmpdir;
    u32 uid = 0;
};

// absolute, without trailing slash
struct host_paths final {
    std::string home;
    std::string runtime_dir;
    std::string lock_file;
    std::string socket_file;
    std::string config_dir;
    std::string config_file;
    std::string temporary_root;
    std::string instances_dir;
    std::string cache_root;
};

// relative XDG_* and TMPDIR values count as unset. fails only when home is not absolute
bool paths_resolve(const path_inputs &in, host_paths *out, std::string *error);

bool paths_is_absolute(std::string_view path);

std::string paths_join(std::string_view dir, std::string_view name);

// expands "~" and a leading "~/". "~user" stays as it is
std::string paths_expand_home(std::string_view path, std::string_view home);

std::string paths_temporary_dir(const host_paths &paths, std::string_view instance);
std::string paths_persistent_dir(const host_paths &paths, std::string_view instance);

// reads the environment and the user database. call before any thread starts
path_inputs paths_inputs_from_process();

// creates dir with mode 0700 if missing. refuses a symlink, a non-directory, another owner, or
// any group or other permission bit, since the fallback roots live in the shared /tmp
bool paths_prepare_private_root(const std::string &dir, std::string *error);

// creates dir and its missing parents with mode 0700
bool paths_make_dirs(const std::string &dir, std::string *error);

// removes dir recursively without following symlinks or crossing into another filesystem. a
// missing dir is success. refuses unless dir, with its parent resolved, lies strictly inside base
// with every symlink resolved. a symlink as dir is removed, not its target
bool paths_remove_tree(const std::string &base, const std::string &dir, std::string *error);
