#pragma once

#include "core/types.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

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

plugin_file_status plugin_file_stat(const std::string &path, plugin_file_id *id, std::string *cause);

bool plugin_file_fstat(int fd, plugin_file_id *id, std::string *cause);

plugin_file_status plugin_file_read(
    const std::string &path, std::vector<u8> *bytes, plugin_file_id *id, std::string *cause);

bool plugin_file_replace(const std::string &path, std::span<const u8> bytes, std::string *cause);
