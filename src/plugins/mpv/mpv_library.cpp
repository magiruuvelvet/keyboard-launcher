#include "plugins/mpv/mpv_library.h"

#include "core/str.h"
#include "core/types.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <dirent.h>
#include <sys/stat.h>

namespace {

// the length of name without its extension when the extension is listed, otherwise 0. a name
// that is only an extension, such as ".mkv", has none
std::size_t listed_stem_len(std::string_view name, std::span<const std::string> extensions) {
    const std::size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0) {
        return 0;
    }

    const std::string_view extension = name.substr(dot + 1);
    for (const std::string &listed : extensions) {
        if (str_ascii_iequal(extension, listed)) {
            return dot;
        }
    }

    return 0;
}

bool is_listed_file(const std::string &path, const struct stat &link_info) {
    if (S_ISREG(link_info.st_mode)) {
        return true;
    }

    struct stat target{};
    return S_ISLNK(link_info.st_mode) && ::stat(path.c_str(), &target) == 0 && S_ISREG(target.st_mode);
}

// reads one directory, appending videos to out and subdirectories to pending
bool scan_dir(
    const mpv_scan_rules &rules, const std::string &relative, std::vector<mpv_video> *out,
    std::vector<std::string> *pending, std::string *cause) {
    const std::string dir_path = relative.empty() ? rules.root : mpv_join(rules.root, relative);

    DIR *dir = ::opendir(dir_path.c_str());
    if (dir == nullptr) {
        *cause = "cannot read " + dir_path + ": " + std::strerror(errno);
        return false;
    }

    while (const dirent *entry = ::readdir(dir)) {
        const std::string_view name = entry->d_name;
        if (name == "." || name == "..") {
            continue;
        }

        std::string child = relative.empty() ? std::string{name} : relative + "/" + std::string{name};
        const std::string child_path = mpv_join(rules.root, child);

        struct stat info{};
        if (::lstat(child_path.c_str(), &info) != 0) {
            continue;
        }

        if (S_ISDIR(info.st_mode)) {
            if (!rules.hide_dot_directories || name.front() != '.') {
                pending->push_back(std::move(child));
            }
            continue;
        }

        const std::size_t stem_len = listed_stem_len(name, rules.extensions);
        if (stem_len == 0 || !is_listed_file(child_path, info)) {
            continue;
        }

        const std::size_t name_offset = child.size() - name.size();
        out->push_back(
            mpv_video{std::move(child), static_cast<u32>(name_offset + stem_len), static_cast<u32>(name_offset)});
    }

    ::closedir(dir);
    return true;
}

} // namespace

std::string mpv_join(std::string_view dir, std::string_view relative) {
    std::string out{dir};
    if (out.empty() || out.back() != '/') {
        out.push_back('/');
    }
    out.append(relative);
    return out;
}

bool mpv_library_scan(
    const mpv_scan_rules &rules, std::vector<mpv_video> *out, std::string *cause, std::vector<std::string> *skipped) {
    out->clear();
    skipped->clear();

    // directories still to read, an explicit stack keeps deep trees off the call stack
    std::vector<std::string> pending;
    if (!scan_dir(rules, {}, out, &pending, cause)) {
        return false;
    }

    while (!pending.empty()) {
        const std::string relative = std::move(pending.back());
        pending.pop_back();
        std::string dir_cause;
        if (!scan_dir(rules, relative, out, &pending, &dir_cause)) {
            skipped->push_back(std::move(dir_cause));
        }
    }

    std::sort(out->begin(), out->end(), [](const mpv_video &a, const mpv_video &b) {
        return a.path < b.path;
    });

    return true;
}
