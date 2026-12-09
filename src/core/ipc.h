#pragma once

#include "core/types.h"
#include "core/wake.h"

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

enum class ipc_command {
    toggle,
    show,
    hide,
    reload,
    quit,
};

// a request line including its newline
constexpr u32 IPC_MAX_REQUEST = 4096;

// how long a connection may take to deliver its request line
constexpr int IPC_REQUEST_TIMEOUT_MS = 500;

// the command word of a request line, without its newline
bool ipc_parse_command(std::string_view word, ipc_command *out);
std::string_view ipc_command_word(ipc_command command);

// "ok\n" without diagnostics, else "error <count>\n" and one line per diagnostic with control
// bytes escaped
std::string ipc_format_reply(std::span<const std::string> diagnostics);

enum class ipc_reply_status {
    incomplete, // a prefix of a valid reply
    ok,
    error,
    malformed,
};

// diagnostics receives the escaped lines of an error reply
ipc_reply_status ipc_parse_reply(std::string_view data, std::vector<std::string> *diagnostics);

// the server owns the socket and a thread that serves one connection at a time. a known command
// waits for the main thread to take it and reply, an unknown one gets its error reply right away.
// connections from another uid, or whose request is late, too long, not UTF-8 or followed by more
// bytes, are closed without a reply
struct ipc_server;

struct ipc_server_stop final {
    // answers a command that is still waiting with an error, then joins the thread and removes
    // the socket file
    void operator()(ipc_server *server) const;
};

using ipc_server_ptr = std::unique_ptr<ipc_server, ipc_server_stop>;

// replaces a leftover socket file at path, which is only safe under the singleton lock, and binds
// it with mode 0600. notify runs on the server thread when a command waits. nullptr with error
// when the socket can't be set up
ipc_server_ptr ipc_server_start(const std::string &path, wake_notify notify, std::string *error);

// main thread: the waiting command, if any. every taken command needs exactly one reply
bool ipc_server_take(ipc_server *server, ipc_command *out);
void ipc_server_reply(ipc_server *server, std::span<const std::string> diagnostics);

enum class ipc_client_status {
    ok,
    host_error, // diagnostics hold the host's lines
    no_host,
    failed, // diagnostics hold one message
};

// sends one command and blocks on the reply without a timeout
ipc_client_status ipc_client_send(const std::string &path, ipc_command command, std::vector<std::string> *diagnostics);
