#include "core/paths.h"

#include "core/log.h"

#include <fmt/format.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <ftw.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr int REMOVE_TREE_OPEN_FDS = 16;

std::string env_or_empty(const char *name) {
    const char *value = std::getenv(name);
    return value ? std::string{value} : std::string{};
}

std::string home_from_passwd(uid_t uid) {
    const long hint = ::sysconf(_SC_GETPW_R_SIZE_MAX);
    std::vector<char> buffer(hint > 0 ? static_cast<std::size_t>(hint) : 1024);
    passwd entry{};
    passwd *result = nullptr;
    for (;;) {
        const int rc = ::getpwuid_r(uid, &entry, buffer.data(), buffer.size(), &result);
        if (rc == ERANGE && buffer.size() < 1024 * 1024) {
            buffer.resize(buffer.size() * 2);
            continue;
        }
        if (rc != 0 || result == nullptr || result->pw_dir == nullptr) {
            return {};
        }
        return std::string{result->pw_dir};
    }
}

std::string failure(std::string_view what, const std::string &path, int err) {
    return fmt::format("cannot {} {}: {}", what, path, std::strerror(err));
}

bool make_dir(const std::string &path, std::string *error) {
    if (::mkdir(path.c_str(), 0700) == 0) {
        log_debug("{}: created", path);
        return true;
    }
    if (errno == EEXIST) {
        return true;
    }

    const int err = errno;

    // some systems report EACCES or EROFS for an existing directory in a protected parent
    struct stat st{};
    if (::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
        return true;
    }

    *error = failure("create", path, err);
    log_debug("{}: cannot create: {}", path, std::strerror(err));
    return false;
}

} // namespace

path_inputs paths_inputs_from_process() {
    path_inputs in;
    in.uid = static_cast<u32>(::getuid());
    in.home = env_or_empty("HOME");
    if (in.home.empty()) {
        in.home = home_from_passwd(::getuid());
    }
    in.xdg_runtime_dir = env_or_empty("XDG_RUNTIME_DIR");
    in.xdg_config_home = env_or_empty("XDG_CONFIG_HOME");
    in.xdg_cache_home = env_or_empty("XDG_CACHE_HOME");
    in.tmpdir = env_or_empty("TMPDIR");
    return in;
}

bool paths_prepare_private_root(const std::string &dir, std::string *error) {
    if (!make_dir(dir, error)) {
        return false;
    }
    struct stat st{};
    if (::lstat(dir.c_str(), &st) != 0) {
        *error = failure("inspect", dir, errno);
        return false;
    }
    if (S_ISLNK(st.st_mode)) {
        *error = fmt::format("refusing {}: is a symlink", dir);
        return false;
    }
    if (!S_ISDIR(st.st_mode)) {
        *error = fmt::format("refusing {}: is not a directory", dir);
        return false;
    }
    if (st.st_uid != ::getuid()) {
        *error = fmt::format("refusing {}: is owned by uid {}", dir, st.st_uid);
        return false;
    }
    if ((st.st_mode & 077) != 0) {
        *error = fmt::format("refusing {}: mode {:o} grants group or other access", dir, st.st_mode & 0777);
        return false;
    }
    return true;
}

bool paths_make_dirs(const std::string &dir, std::string *error) {
    for (std::size_t slash = dir.find('/', 1); slash != std::string::npos; slash = dir.find('/', slash + 1)) {
        if (!make_dir(dir.substr(0, slash), error)) {
            return false;
        }
    }
    if (!make_dir(dir, error)) {
        return false;
    }

    // an existing entry passes mkdir; a symlink to a directory is accepted here
    struct stat st{};
    if (::stat(dir.c_str(), &st) != 0) {
        *error = failure("inspect", dir, errno);
        return false;
    }
    if (!S_ISDIR(st.st_mode)) {
        *error = fmt::format("cannot use {}: is not a directory", dir);
        return false;
    }
    return true;
}

bool paths_remove_tree(const std::string &dir, std::string *error) {
    // FTW_PHYS reports symlinks as entries instead of following them; FTW_DEPTH visits
    // children before their directory. a nonzero callback result ends the walk and is returned
    const int rc = ::nftw(
        dir.c_str(),
        +[](const char *path, const struct stat *, int, struct FTW *) -> int {
            return std::remove(path) == 0 ? 0 : errno;
        },
        REMOVE_TREE_OPEN_FDS, FTW_DEPTH | FTW_PHYS);

    const int err = rc == -1 ? errno : rc;

    // entries that vanish during the walk count as removed
    if (err == 0 || err == ENOENT) {
        log_debug(
            "{}: {}", dir,
            err == 0   ? "removed"
            : rc == -1 ? "nothing to remove"
                       : "removed, entries vanished during nftw");
        return true;
    }

    *error = failure("remove", dir, err);
    log_debug("{}: cannot remove: {}", dir, std::strerror(err));
    return false;
}
