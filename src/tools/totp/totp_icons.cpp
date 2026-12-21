#include "tools/totp/totp_icons.h"

#include "core/paths.h"
#include "core/types.h"
#include "plugins/shared/plugin_file.h"

#include <cerrno>
#include <cstring>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

namespace {

bool working_dir(std::string *out, std::string *error) {
    std::vector<char> buffer(256);
    while (::getcwd(buffer.data(), buffer.size()) == nullptr) {
        if (errno != ERANGE) {
            *error = std::string{"cannot read the working directory: "} + std::strerror(errno);
            return false;
        }
        buffer.resize(buffer.size() * 2);
    }
    out->assign(buffer.data());
    return true;
}

// path made absolute against the working directory, then "." and empty components dropped and each
// ".." removing the component before it, without looking at the file system
bool absolute_normal(std::string_view path, std::string *out, std::string *error) {
    std::string joined;
    if (paths_is_absolute(path)) {
        joined = path;
    } else {
        if (!working_dir(&joined, error)) {
            return false;
        }
        joined = paths_join(joined, path);
    }

    std::vector<std::string_view> parts;
    const std::string_view rest = joined;
    std::size_t start = 0;
    while (start <= rest.size()) {
        const std::size_t slash = rest.find('/', start);
        const std::size_t end = slash == std::string_view::npos ? rest.size() : slash;
        const std::string_view part = rest.substr(start, end - start);
        if (part == "..") {
            if (!parts.empty()) {
                parts.pop_back();
            }
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        start = end + 1;
    }

    out->clear();
    for (const std::string_view part : parts) {
        out->push_back('/');
        out->append(part);
    }
    if (out->empty()) {
        out->push_back('/');
    }
    return true;
}

// the part of path below dir, both absolute and normal. empty when path isn't strictly below dir
std::string_view below(std::string_view dir, std::string_view path) {
    const std::size_t prefix = dir == "/" ? 1 : dir.size() + 1;
    if (path.size() <= prefix || !path.starts_with(dir) || path[prefix - 1] != '/') {
        return {};
    }
    return path.substr(prefix);
}

bool make_icons_dir(const std::string &dir, std::string *error) {
    if (::mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST) {
        *error = "cannot create " + dir + ": " + std::strerror(errno);
        return false;
    }
    struct stat st{};
    if (::stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        *error = dir + " is not a directory";
        return false;
    }
    return true;
}

} // namespace

bool totp_icons_place(const std::string &database, const std::string &path, std::string *stored, std::string *error) {
    std::string source;
    std::string database_dir;
    if (!absolute_normal(path, &source, error) || !absolute_normal(plugin_file_dir(database), &database_dir, error)) {
        return false;
    }

    // checked before opening, which would block on a FIFO
    struct stat st{};
    if (::stat(source.c_str(), &st) != 0) {
        *error = "cannot use " + path + ": " + std::strerror(errno);
        return false;
    }
    if (!S_ISREG(st.st_mode)) {
        *error = "cannot use " + path + ": not a regular file";
        return false;
    }

    const std::string icons_dir = paths_join(database_dir, TOTP_ICONS_DIR);
    if (const std::string_view inside = below(icons_dir, source); !inside.empty()) {
        *stored = paths_join(TOTP_ICONS_DIR, inside);
        return true;
    }

    std::vector<u8> bytes;
    plugin_file_id id;
    std::string cause;
    if (plugin_file_read(source, &bytes, &id, &cause) != plugin_file_status::ok) {
        *error = "cannot read " + path + ": " + cause;
        return false;
    }

    const std::string_view name = std::string_view{source}.substr(source.rfind('/') + 1);
    const std::string target = paths_join(icons_dir, name);
    std::vector<u8> existing;

    switch (plugin_file_read(target, &existing, &id, &cause)) {
        case plugin_file_status::ok:
            if (existing != bytes) {
                *error = target + " exists with different content";
                return false;
            }
            break;
        case plugin_file_status::missing:
            if (!make_icons_dir(icons_dir, error)) {
                return false;
            }
            if (!plugin_file_replace(target, bytes, &cause)) {
                *error = cause;
                return false;
            }
            break;
        case plugin_file_status::failed:
        default:
            *error = "cannot read " + target + ": " + cause;
            return false;
    }

    *stored = paths_join(TOTP_ICONS_DIR, name);
    return true;
}
