#pragma once

#include "core/types.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// the directory part of path as given, symbolic links unresolved. "." for a bare name
inline std::string plugin_file_dir(std::string_view path) {
    const std::size_t slash = path.rfind('/');

    if (slash == std::string_view::npos) {
        return ".";
    }

    return slash == 0 ? std::string{"/"} : std::string{path.substr(0, slash)};
}

struct plugin_file_id final {
    u64 device = 0;
    u64 inode = 0;
    u64 size = 0;
    s64 mtime_sec = 0;
    s64 mtime_nsec = 0;

    bool operator==(const plugin_file_id &) const = default;
};

enum class plugin_file_status {
    ok,
    missing,
    failed,
};

// cause is the system's reason on failed
plugin_file_status plugin_file_stat(const std::string &path, plugin_file_id *id, std::string *cause);

// the identity of an open file descriptor, rejecting anything but a regular file
bool plugin_file_fstat(int fd, plugin_file_id *id, std::string *cause);

// the whole file and the identity of what was read
plugin_file_status plugin_file_read(
    const std::string &path, std::vector<u8> *bytes, plugin_file_id *id, std::string *cause);

// writes bytes to a temporary file with mode 0600 in path's directory, syncs it, renames it over
// path and syncs the directory. a reader sees either the old or the new file
bool plugin_file_replace(const std::string &path, std::span<const u8> bytes, std::string *cause);
