#pragma once

#include "core/types.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

// a client of mpv's JSON IPC socket. every call opens its own connection and closes it before
// returning, bounded by timeout_ms

enum class mpv_ipc_result {
    ok,
    unreachable, // nothing accepted the connection
    failed,      // an error reply, a malformed reply or the deadline
};

struct mpv_playlist_entry final {
    std::string filename;
    std::string title;    // empty when mpv knows none
    bool current = false; // playlist-current-pos, moves first when switching entries
    bool playing = false; // playlist-playing-pos
};

struct mpv_status final {
    bool has_title = false; // false while mpv plays nothing
    std::string title;
    bool paused = false;
    std::vector<mpv_playlist_entry> playlist;
};

// reads media-title, pause and playlist
mpv_ipc_result mpv_ipc_status(const std::string &socket, u32 timeout_ms, mpv_status *out, std::string *cause);

// sends one command made of string arguments and waits for its reply
mpv_ipc_result mpv_ipc_command(
    const std::string &socket, u32 timeout_ms, std::span<const std::string_view> args, std::string *cause);

// sends quit, then waits until the socket refuses connections or no longer exists. failed when
// it still accepts them at the deadline
mpv_ipc_result mpv_ipc_quit(const std::string &socket, u32 timeout_ms, std::string *cause);
