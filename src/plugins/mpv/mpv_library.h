#pragma once

#include "core/types.h"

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

// dir and a relative path below it
std::string mpv_join(std::string_view dir, std::string_view relative);

struct mpv_scan_rules final {
    std::string root;
    std::vector<std::string> extensions; // without the dot, ASCII case-insensitive
    bool hide_dot_directories = true;    // directories below root whose name starts with '.'
};

// the regular files below the root whose extension is listed, sorted bytewise by relative path.
// symbolic links to files are followed, those to directories are not. false with cause when the
// root can't be read. every other unreadable directory is skipped and described in skipped
bool mpv_library_scan(
    const mpv_scan_rules &rules, std::vector<mpv_video> *out, std::string *cause, std::vector<std::string> *skipped);
