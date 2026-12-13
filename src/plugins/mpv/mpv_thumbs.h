#pragma once

#include "core/plugin_abi.h"
#include "core/types.h"

#include <span>
#include <string>
#include <string_view>

// generates PNG thumbnails into a directory on its own threads and delivers them through set image

struct mpv_thumbs;

struct mpv_thumb_request final {
    std::string_view key;
    std::string source; // absolute path of the video
};

// nullptr when out of memory
mpv_thumbs *mpv_thumbs_start(const kbl_host *host, kbl_instance *instance, std::string dir);

// stops and joins every thread, then frees thumbs. null is ignored
void mpv_thumbs_stop(mpv_thumbs *thumbs);

// a valid thumbnail gets its set image call at once. every other request moves ahead of earlier
// ones in request order, unless its generation failed before
void mpv_thumbs_request(mpv_thumbs *thumbs, u64 generation, std::span<const mpv_thumb_request> requests);
