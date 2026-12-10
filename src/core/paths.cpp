#include "core/paths.h"

#include <fmt/format.h>

namespace {

constexpr std::string_view APP_DIR = "keyboard-launcher";

std::string strip_trailing_slashes(std::string_view path) {
    while (path.size() > 1 && path.back() == '/') {
        path.remove_suffix(1);
    }
    return std::string{path};
}

// an unset or relative value takes the fallback
std::string base_dir(std::string_view value, std::string_view fallback) {
    return strip_trailing_slashes(paths_is_absolute(value) ? value : fallback);
}

} // namespace

bool paths_resolve(const path_inputs &in, host_paths *out, std::string *error) {
    if (!paths_is_absolute(in.home)) {
        *error = "HOME is not an absolute path";
        return false;
    }
    const std::string home = strip_trailing_slashes(in.home);
    const std::string uid_dir = fmt::format("{}-{}", APP_DIR, in.uid);

    out->home = home;
    out->runtime_dir = paths_is_absolute(in.xdg_runtime_dir)
                           ? paths_join(strip_trailing_slashes(in.xdg_runtime_dir), APP_DIR)
                           : paths_join("/tmp", uid_dir);
    out->lock_file = paths_join(out->runtime_dir, "lock");
    out->socket_file = paths_join(out->runtime_dir, "socket");
    out->config_dir = paths_join(base_dir(in.xdg_config_home, paths_join(home, ".config")), APP_DIR);
    out->config_file = paths_join(out->config_dir, "config.yaml");
    out->temporary_root = paths_join(base_dir(in.tmpdir, "/tmp"), uid_dir);
    out->instances_dir = paths_join(out->temporary_root, "instances");
    out->cache_root = paths_join(base_dir(in.xdg_cache_home, paths_join(home, ".cache")), APP_DIR);
    return true;
}

bool paths_is_absolute(std::string_view path) {
    return !path.empty() && path.front() == '/';
}

std::string paths_join(std::string_view dir, std::string_view name) {
    std::string out{dir};
    if (out.empty() || out.back() != '/') {
        out += '/';
    }
    out += name;
    return out;
}

std::string paths_expand_home(std::string_view path, std::string_view home) {
    if (path == "~") {
        return std::string{home};
    }
    if (path.starts_with("~/")) {
        return paths_join(home, path.substr(2));
    }
    return std::string{path};
}

std::string paths_temporary_dir(const host_paths &paths, std::string_view instance) {
    return paths_join(paths.instances_dir, instance);
}

std::string paths_persistent_dir(const host_paths &paths, std::string_view instance) {
    return paths_join(paths.cache_root, instance);
}
