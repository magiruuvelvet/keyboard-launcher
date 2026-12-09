#include "core/ipc.h"

#include "core/ipc_peer.h"
#include "core/log.h"
#include "core/utf8.h"

#include <fmt/format.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>
#include <thread>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

constexpr std::string_view LOG_TAG = "ipc";
constexpr std::string_view SHUTDOWN_DIAGNOSTIC = "host is shutting down";
constexpr std::string_view UNKNOWN_DIAGNOSTIC = "unknown command";
constexpr int LISTEN_BACKLOG = 16;
constexpr int ACCEPT_RETRY_MS = 100;

enum class exchange_state {
    idle,
    waiting, // for ipc_server_take
    taken,   // waiting for ipc_server_reply
    replied,
};

using steady_clock = std::chrono::steady_clock;

std::string single_error(std::string_view diagnostic) {
    const std::string diagnostics[] = {std::string{diagnostic}};
    return ipc_format_reply(diagnostics);
}

bool make_address(const std::string &path, sockaddr_un *out, std::string *error) {
    *out = sockaddr_un{};
    out->sun_family = AF_UNIX;
    if (path.size() >= sizeof(out->sun_path)) {
        *error = fmt::format("socket path {} is longer than {} bytes", path, sizeof(out->sun_path) - 1);
        return false;
    }
    std::memcpy(out->sun_path, path.c_str(), path.size() + 1);
    return true;
}

// the socket calls take the generic address type that every concrete one starts with
const sockaddr *generic_address(const sockaddr_un *address) {
    return reinterpret_cast<const sockaddr *>(address);
}

bool set_nonblocking(int fd) {
    const int flags = ::fcntl(fd, F_GETFL);
    return flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

// false once the deadline passes or poll fails
bool wait_ready(int fd, short events, steady_clock::time_point deadline) {
    for (;;) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - steady_clock::now());
        if (left.count() <= 0) {
            return false;
        }
        pollfd entry{fd, events, 0};
        const int timeout = static_cast<int>(std::min<s64>(left.count(), std::numeric_limits<int>::max()));
        const int rc = ::poll(&entry, 1, timeout);
        if (rc > 0) {
            return true;
        }
        if (rc < 0 && errno != EINTR) {
            return false;
        }
    }
}

// the request line without its newline. false with reason
bool read_request(int fd, std::string *line, std::string *reason) {
    char buffer[IPC_MAX_REQUEST];
    std::size_t used = 0;
    const steady_clock::time_point deadline = steady_clock::now() + std::chrono::milliseconds{IPC_REQUEST_TIMEOUT_MS};
    for (;;) {
        if (!wait_ready(fd, POLLIN, deadline)) {
            *reason = "no request line in time";
            return false;
        }
        const ssize_t n = ::read(fd, buffer + used, sizeof(buffer) - used);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            *reason = std::strerror(errno);
            return false;
        }
        if (n == 0) {
            *reason = "closed before a newline";
            return false;
        }

        const std::string_view chunk{buffer + used, static_cast<std::size_t>(n)};
        const std::size_t start = used;
        used += static_cast<std::size_t>(n);
        const std::size_t newline = chunk.find('\n');
        if (newline != std::string_view::npos) {
            if (start + newline + 1 != used) {
                *reason = "bytes after the request line";
                return false;
            }
            line->assign(buffer, start + newline);
            return true;
        }
        if (used == sizeof(buffer)) {
            *reason = fmt::format("request line longer than {} bytes", sizeof(buffer));
            return false;
        }
    }
}

bool write_all(int fd, std::string_view data, steady_clock::time_point deadline) {
    while (!data.empty()) {
        const ssize_t n = ::send(fd, data.data(), data.size(), MSG_NOSIGNAL);
        if (n >= 0) {
            data.remove_prefix(static_cast<std::size_t>(n));
            continue;
        }
        if (errno == EINTR) {
            continue;
        }
        if ((errno != EAGAIN && errno != EWOULDBLOCK) || !wait_ready(fd, POLLOUT, deadline)) {
            return false;
        }
    }
    return true;
}

} // namespace

struct ipc_server final {
    std::string path;
    bool bound = false;
    int listen_fd = -1;
    wake_ptr shutdown;
    wake_notify notify;
    std::thread thread;

    std::mutex mutex;
    std::condition_variable replied;
    exchange_state state = exchange_state::idle;
    bool stopping = false;
    ipc_command command = ipc_command::toggle;
    std::string reply;
};

namespace {

std::string await_reply(ipc_server *server, ipc_command command) {
    std::unique_lock<std::mutex> lock{server->mutex};
    if (server->stopping) {
        return single_error(SHUTDOWN_DIAGNOSTIC);
    }
    server->command = command;
    server->state = exchange_state::waiting;
    lock.unlock();
    server->notify.fn(server->notify.context);
    lock.lock();
    server->replied.wait(lock, [server] {
        return server->state == exchange_state::replied;
    });
    server->state = exchange_state::idle;
    return std::move(server->reply);
}

void serve(ipc_server *server, int fd) {
    u32 uid = 0;
    if (!ipc_peer_uid(fd, &uid)) {
        log_print(LOG_TAG, "cannot read the peer uid: {}", std::strerror(errno));
        return;
    }
    if (uid != static_cast<u32>(::getuid())) {
        log_print(LOG_TAG, "rejected a connection from uid {}", uid);
        return;
    }

    std::string line;
    std::string reason;
    if (!read_request(fd, &line, &reason)) {
        log_debug("ipc: request dropped: {}", reason);
        return;
    }
    if (!utf8_valid(line)) {
        log_debug("ipc: request dropped: not UTF-8");
        return;
    }

    ipc_command command = ipc_command::toggle;
    const std::string reply =
        ipc_parse_command(line, &command) ? await_reply(server, command) : single_error(UNKNOWN_DIAGNOSTIC);
    const steady_clock::time_point deadline = steady_clock::now() + std::chrono::milliseconds{IPC_REQUEST_TIMEOUT_MS};
    if (!write_all(fd, reply, deadline)) {
        log_debug("ipc: reply not delivered");
    }
}

void run_server(ipc_server *server) {
    pollfd fds[] = {
        {server->listen_fd, POLLIN, 0},
        {wake_fd(server->shutdown.get()), POLLIN, 0},
    };
    for (;;) {
        if (::poll(fds, 2, -1) < 0) {
            if (errno == EINTR) {
                continue;
            }
            log_print(LOG_TAG, "poll failed: {}", std::strerror(errno));
            return;
        }
        if (fds[1].revents != 0) {
            return;
        }
        if (fds[0].revents == 0) {
            continue;
        }

        const int fd = ::accept(server->listen_fd, nullptr, nullptr);
        if (fd < 0) {
            if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK && errno != ECONNABORTED) {
                // a descriptor shortage keeps the listen socket readable, waiting avoids a busy loop
                log_print(LOG_TAG, "accept failed: {}", std::strerror(errno));
                ::poll(&fds[1], 1, ACCEPT_RETRY_MS);
            }
            continue;
        }
        // stays out of children: spawn closes every descriptor above 2
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        if (set_nonblocking(fd)) {
            serve(server, fd);
        }
        ::close(fd);
    }
}

} // namespace

void ipc_server_stop::operator()(ipc_server *server) const {
    if (server->thread.joinable()) {
        {
            const std::lock_guard<std::mutex> lock{server->mutex};
            server->stopping = true;
            if (server->state == exchange_state::waiting || server->state == exchange_state::taken) {
                server->reply = single_error(SHUTDOWN_DIAGNOSTIC);
                server->state = exchange_state::replied;
                server->replied.notify_one();
            }
        }
        wake_signal(server->shutdown.get());
        server->thread.join();
    }
    if (server->listen_fd >= 0) {
        ::close(server->listen_fd);
    }
    if (server->bound) {
        ::unlink(server->path.c_str());
    }
    delete server;
}

ipc_server_ptr ipc_server_start(const std::string &path, wake_notify notify, std::string *error) {
    sockaddr_un address;
    if (!make_address(path, &address, error)) {
        return nullptr;
    }

    ipc_server_ptr server{new (std::nothrow) ipc_server{}};
    if (server == nullptr) {
        *error = "cannot start the IPC server: out of memory";
        return nullptr;
    }
    server->path = path;
    server->notify = notify;

    server->shutdown = wake_open(error);
    if (server->shutdown == nullptr) {
        return nullptr;
    }

    server->listen_fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (server->listen_fd < 0) {
        *error = fmt::format("cannot create a socket: {}", std::strerror(errno));
        return nullptr;
    }
    if (::unlink(path.c_str()) != 0 && errno != ENOENT) {
        *error = fmt::format("cannot remove {}: {}", path, std::strerror(errno));
        return nullptr;
    }
    if (::bind(server->listen_fd, generic_address(&address), sizeof(address)) != 0) {
        *error = fmt::format("cannot bind {}: {}", path, std::strerror(errno));
        return nullptr;
    }
    server->bound = true;

    // nobody else can reach the file in between: the runtime directory is private
    if (::chmod(path.c_str(), 0600) != 0 || ::listen(server->listen_fd, LISTEN_BACKLOG) != 0) {
        *error = fmt::format("cannot listen on {}: {}", path, std::strerror(errno));
        return nullptr;
    }

    server->thread = std::thread{run_server, server.get()};
    return server;
}

bool ipc_server_take(ipc_server *server, ipc_command *out) {
    const std::lock_guard<std::mutex> lock{server->mutex};
    if (server->state != exchange_state::waiting) {
        return false;
    }
    *out = server->command;
    server->state = exchange_state::taken;
    return true;
}

void ipc_server_reply(ipc_server *server, std::span<const std::string> diagnostics) {
    std::string reply = ipc_format_reply(diagnostics);
    const std::lock_guard<std::mutex> lock{server->mutex};
    if (server->state != exchange_state::taken) {
        return;
    }
    server->reply = std::move(reply);
    server->state = exchange_state::replied;
    server->replied.notify_one();
}

namespace {

ipc_client_status client_failure(std::vector<std::string> *diagnostics, std::string message) {
    diagnostics->assign(1, std::move(message));
    return ipc_client_status::failed;
}

ipc_client_status exchange(
    int fd, const sockaddr_un &address, ipc_command command, std::vector<std::string> *diagnostics) {
    if (::connect(fd, generic_address(&address), sizeof(address)) != 0) {
        if (errno == ENOENT || errno == ECONNREFUSED) {
            return ipc_client_status::no_host;
        }
        return client_failure(diagnostics, fmt::format("cannot connect: {}", std::strerror(errno)));
    }

    const std::string request = fmt::format("{}\n", ipc_command_word(command));
    if (!write_all(fd, request, steady_clock::time_point::max())) {
        return client_failure(diagnostics, fmt::format("cannot send the command: {}", std::strerror(errno)));
    }

    std::string data;
    char buffer[4096];
    for (;;) {
        const ssize_t n = ::read(fd, buffer, sizeof(buffer));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return client_failure(diagnostics, fmt::format("cannot read the reply: {}", std::strerror(errno)));
        }
        if (n == 0) {
            return client_failure(diagnostics, "the host closed the connection without a complete reply");
        }
        data.append(buffer, static_cast<std::size_t>(n));
        switch (ipc_parse_reply(data, diagnostics)) {
            case ipc_reply_status::incomplete:
                break;
            case ipc_reply_status::ok:
                return ipc_client_status::ok;
            case ipc_reply_status::error:
                return ipc_client_status::host_error;
            case ipc_reply_status::malformed:
            default:
                return client_failure(diagnostics, "the host sent a malformed reply");
        }
    }
}

} // namespace

ipc_client_status ipc_client_send(const std::string &path, ipc_command command, std::vector<std::string> *diagnostics) {
    diagnostics->clear();
    sockaddr_un address;
    std::string error;
    if (!make_address(path, &address, &error)) {
        return client_failure(diagnostics, std::move(error));
    }

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return client_failure(diagnostics, fmt::format("cannot create a socket: {}", std::strerror(errno)));
    }
    const ipc_client_status status = exchange(fd, address, command, diagnostics);
    ::close(fd);
    return status;
}
