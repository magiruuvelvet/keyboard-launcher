#include "core/ipc.h"
#include "core/paths.h"
#include "core/types.h"
#include "core/wake.h"

#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>

#include <cerrno>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

constexpr int TEST_TIMEOUT_MS = 10000;

// a sockaddr_un is passed to the socket calls as the generic sockaddr it starts with
int raw_connect(const std::string &path) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    REQUIRE(path.size() < sizeof(address.sun_path));
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    REQUIRE(fd >= 0);
    REQUIRE(::connect(fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0);
    return fd;
}

// sends request, optionally ends the write side, and reads until the server closes
std::string raw_exchange(const std::string &path, std::string_view request, bool end_write) {
    const int fd = raw_connect(path);
    if (!request.empty()) {
        REQUIRE(::send(fd, request.data(), request.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(request.size()));
    }
    if (end_write) {
        ::shutdown(fd, SHUT_WR);
    }
    std::string reply;
    char buffer[256];
    for (;;) {
        const ssize_t n = ::read(fd, buffer, sizeof(buffer));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        reply.append(buffer, static_cast<std::size_t>(n));
    }
    ::close(fd);
    return reply;
}

struct test_server final {
    test_scratch_dir scratch;
    std::string path;
    wake_ptr waiting;
    ipc_server_ptr server;

    explicit test_server() : path(paths_join(this->scratch.path, "socket")) {
        std::string error;
        this->waiting = wake_open(&error);
        REQUIRE(this->waiting != nullptr);
        const wake_notify notify{+[](void *context) {
                                     wake_signal(static_cast<wake *>(context));
                                 },
            this->waiting.get()};
        this->server = ipc_server_start(this->path, notify, &error);
        REQUIRE(this->server != nullptr);
    }

    // waits for the notification of a waiting command
    bool notified() {
        pollfd fd{wake_fd(this->waiting.get()), POLLIN, 0};
        if (::poll(&fd, 1, TEST_TIMEOUT_MS) <= 0) {
            return false;
        }
        wake_clear(this->waiting.get());
        return true;
    }

    // answers the next command
    bool answer(ipc_command *taken, std::span<const std::string> diagnostics) {
        if (!this->notified() || !ipc_server_take(this->server.get(), taken)) {
            return false;
        }
        ipc_server_reply(this->server.get(), diagnostics);
        return true;
    }
};

struct client_result final {
    ipc_client_status status = ipc_client_status::failed;
    std::vector<std::string> diagnostics;
};

} // namespace

TEST_CASE("ipc: command words", "[ipc]") {
    ipc_command command = ipc_command::toggle;
    for (const std::string_view word : {"toggle", "show", "hide", "reload", "quit"}) {
        REQUIRE(ipc_parse_command(word, &command));
        CHECK(ipc_command_word(command) == word);
    }
    CHECK_FALSE(ipc_parse_command("Show", &command));
    CHECK_FALSE(ipc_parse_command("show ", &command));
    CHECK_FALSE(ipc_parse_command("", &command));
}

TEST_CASE("ipc: reply format", "[ipc]") {
    CHECK(ipc_format_reply({}) == "ok\n");
    const std::vector<std::string> diagnostics = {"config.yaml:3: bad", "two\nlines\x7f"};
    CHECK(ipc_format_reply(diagnostics) == "error 2\nconfig.yaml:3: bad\ntwo\\x0alines\\x7f\n");
}

TEST_CASE("ipc: reply parsing", "[ipc]") {
    std::vector<std::string> diagnostics;
    CHECK(ipc_parse_reply("", &diagnostics) == ipc_reply_status::incomplete);
    CHECK(ipc_parse_reply("o", &diagnostics) == ipc_reply_status::incomplete);
    CHECK(ipc_parse_reply("ok\n", &diagnostics) == ipc_reply_status::ok);
    CHECK(ipc_parse_reply("ok\nx", &diagnostics) == ipc_reply_status::malformed);
    CHECK(ipc_parse_reply("okay\n", &diagnostics) == ipc_reply_status::malformed);
    CHECK(ipc_parse_reply("error 12", &diagnostics) == ipc_reply_status::incomplete);
    CHECK(ipc_parse_reply("error 2\none\n", &diagnostics) == ipc_reply_status::incomplete);
    CHECK(diagnostics.empty());
    CHECK(ipc_parse_reply("error 0\n", &diagnostics) == ipc_reply_status::malformed);
    CHECK(ipc_parse_reply("error 01\nx\n", &diagnostics) == ipc_reply_status::malformed);
    CHECK(ipc_parse_reply("error x", &diagnostics) == ipc_reply_status::malformed);
    CHECK(ipc_parse_reply("error 1234567890", &diagnostics) == ipc_reply_status::malformed);
    CHECK(ipc_parse_reply("error 1\none\ntwo\n", &diagnostics) == ipc_reply_status::malformed);
    CHECK(ipc_parse_reply("hello", &diagnostics) == ipc_reply_status::malformed);

    REQUIRE(ipc_parse_reply("error 2\none\n\n", &diagnostics) == ipc_reply_status::error);
    CHECK(diagnostics == std::vector<std::string>{"one", ""});
}

TEST_CASE("ipc: a command waits for the main thread's reply", "[ipc]") {
    test_server server;
    ipc_command taken = ipc_command::toggle;
    CHECK_FALSE(ipc_server_take(server.server.get(), &taken));

    SECTION("ok") {
        client_result result;
        std::thread client{[&server, &result] {
            result.status = ipc_client_send(server.path, ipc_command::show, &result.diagnostics);
        }};
        CHECK(server.answer(&taken, {}));
        client.join();
        CHECK(taken == ipc_command::show);
        CHECK(result.status == ipc_client_status::ok);
        CHECK(result.diagnostics.empty());
    }
    SECTION("error") {
        client_result result;
        std::thread client{[&server, &result] {
            result.status = ipc_client_send(server.path, ipc_command::reload, &result.diagnostics);
        }};
        const std::vector<std::string> diagnostics = {"config.yaml:1: first", "tab\there"};
        CHECK(server.answer(&taken, diagnostics));
        client.join();
        CHECK(taken == ipc_command::reload);
        CHECK(result.status == ipc_client_status::host_error);
        CHECK(result.diagnostics == std::vector<std::string>{"config.yaml:1: first", "tab\\x09here"});
    }
    SECTION("stopping answers a waiting command") {
        client_result result;
        std::thread client{[&server, &result] {
            result.status = ipc_client_send(server.path, ipc_command::quit, &result.diagnostics);
        }};
        REQUIRE(server.notified());
        server.server.reset();
        client.join();
        CHECK(result.status == ipc_client_status::host_error);
        CHECK(result.diagnostics == std::vector<std::string>{"host is shutting down"});
    }
}

TEST_CASE("ipc: the server thread answers or drops bad requests itself", "[ipc]") {
    test_server server;
    CHECK(raw_exchange(server.path, "bogus\n", false) == "error 1\nunknown command\n");

    CHECK(raw_exchange(server.path, "show", true).empty());
    CHECK(raw_exchange(server.path, "show\nhide\n", false).empty());
    CHECK(raw_exchange(server.path, "\xff\n", false).empty());
    CHECK(raw_exchange(server.path, std::string(IPC_MAX_REQUEST, 'a'), false).empty());
    // nothing arrives: closed once the request deadline passes
    CHECK(raw_exchange(server.path, "", false).empty());

    // none of them reached the main thread
    ipc_command taken = ipc_command::toggle;
    CHECK_FALSE(ipc_server_take(server.server.get(), &taken));
}

TEST_CASE("ipc: no host", "[ipc]") {
    const test_scratch_dir scratch;
    const std::string path = paths_join(scratch.path, "socket");
    std::vector<std::string> diagnostics;
    CHECK(ipc_client_send(path, ipc_command::show, &diagnostics) == ipc_client_status::no_host);

    // a socket file without a listener is stale
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    REQUIRE(fd >= 0);
    REQUIRE(::bind(fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0);
    ::close(fd);
    CHECK(ipc_client_send(path, ipc_command::show, &diagnostics) == ipc_client_status::no_host);

    // a new server replaces it, and removes its own on stop
    std::string error;
    ipc_server_ptr server = ipc_server_start(
        path,
        wake_notify{+[](void *) {
                    },
            nullptr},
        &error);
    REQUIRE(server != nullptr);
    CHECK(::access(path.c_str(), F_OK) == 0);
    server.reset();
    CHECK(::access(path.c_str(), F_OK) != 0);
}
