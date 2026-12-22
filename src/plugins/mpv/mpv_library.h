#pragma once

#include "core/types.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct mpv_video final {
    std::string path; // relative to the root
    u32 stem_len;     // length of the path without extension
    u32 name_offset;  // start of the last path component
};

// the relative path without extension, which the filter reads
inline std::string_view mpv_video_stem(const mpv_video &video) {
    return std::string_view{video.path}.substr(0, video.stem_len);
}

// the last path component without extension
inline std::string_view mpv_video_name(const mpv_video &video) {
    return mpv_video_stem(video).substr(video.name_offset);
}

inline std::string_view mpv_video_filename(const mpv_video &video) {
    return std::string_view{video.path}.substr(video.name_offset);
}

// the length of name without its extension when the extension is listed, otherwise 0. a name
// that is only an extension, such as ".mkv", has none
std::size_t mpv_listed_stem_len(std::string_view name, std::span<const std::string> extensions);

struct mpv_scan_rules final {
    std::string root;
    std::vector<std::string> extensions; // without the dot, ASCII case-insensitive
    bool hide_dot_directories = true;    // directories below root whose name starts with '.'
};

// the regular files below the root whose extension is listed, in walk order: a directory's files in
// listing order, then each subdirectory's walk in listing order. symbolic links to files are
// followed, those to directories are not. false with cause when the root can't be read. every
// other unreadable directory is skipped and described in skipped
bool mpv_library_scan(
    const mpv_scan_rules &rules, std::vector<mpv_video> *out, std::string *cause, std::vector<std::string> *skipped);

void mpv_library_sort_paths(std::vector<mpv_video> *videos);

// positions into videos ordered bytewise by relative path, the index mpv_library_find searches
std::vector<u32> mpv_library_index(std::span<const mpv_video> videos);

const mpv_video *mpv_library_find(std::span<const mpv_video> videos, std::span<const u32> index, std::string_view path);
