#include "plugins/mpv/mpv_ipc.h"

#include "core/types.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

using steady_clock = std::chrono::steady_clock;

// mpv never sends lines this long, the bound only stops a misbehaving peer
constexpr std::size_t MAX_LINE = 1 << 20;
constexpr u32 MAX_JSON_DEPTH = 64;
constexpr std::chrono::milliseconds QUIT_POLL_INTERVAL{10};
constexpr std::string_view SUCCESS = "success";

struct connection final {
    int fd;
    steady_clock::time_point deadline;
    std::string pending; // received bytes after the last complete line
};

std::string errno_text() {
    return std::strerror(errno);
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

// false with cause when nothing accepts the connection. the descriptor is non-blocking
bool open_connection(const std::string &socket, steady_clock::time_point deadline, int *fd, std::string *cause) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (socket.size() >= sizeof(address.sun_path)) {
        *cause = socket + " is longer than " + std::to_string(sizeof(address.sun_path) - 1) + " bytes";
        return false;
    }
    std::memcpy(address.sun_path, socket.c_str(), socket.size() + 1);

    const int s = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (s < 0) {
        *cause = "cannot create a socket: " + errno_text();
        return false;
    }
    // the socket calls take the generic address type that every concrete one starts with
    if (::connect(s, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0) {
        bool connected = false;
        if (errno == EINPROGRESS && wait_ready(s, POLLOUT, deadline)) {
            int error = 0;
            socklen_t len = sizeof(error);
            connected = ::getsockopt(s, SOL_SOCKET, SO_ERROR, &error, &len) == 0 && error == 0;
            errno = error;
        }
        if (!connected) {
            *cause = "cannot connect to " + socket + ": " + errno_text();
            ::close(s);
            return false;
        }
    }
    *fd = s;
    return true;
}

bool send_all(connection *conn, std::string_view data, std::string *cause) {
    while (!data.empty()) {
        const ssize_t n = ::send(conn->fd, data.data(), data.size(), MSG_NOSIGNAL);
        if (n >= 0) {
            data.remove_prefix(static_cast<std::size_t>(n));
            continue;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            *cause = "cannot send to mpv: " + errno_text();
            return false;
        }
        if (!wait_ready(conn->fd, POLLOUT, conn->deadline)) {
            *cause = "mpv took no command in time";
            return false;
        }
    }
    return true;
}

// one line without its newline
bool read_line(connection *conn, std::string *line, std::string *cause) {
    for (;;) {
        const std::size_t newline = conn->pending.find('\n');
        if (newline != std::string::npos) {
            line->assign(conn->pending, 0, newline);
            conn->pending.erase(0, newline + 1);
            return true;
        }
        if (conn->pending.size() > MAX_LINE) {
            *cause = "mpv sent a line longer than " + std::to_string(MAX_LINE) + " bytes";
            return false;
        }
        if (!wait_ready(conn->fd, POLLIN, conn->deadline)) {
            *cause = "mpv sent no reply in time";
            return false;
        }
        char buffer[4096];
        const ssize_t n = ::read(conn->fd, buffer, sizeof(buffer));
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            *cause = "cannot read from mpv: " + errno_text();
            return false;
        }
        if (n == 0) {
            *cause = "mpv closed the connection before its reply";
            return false;
        }
        conn->pending.append(buffer, static_cast<std::size_t>(n));
    }
}

struct json_cursor final {
    std::string_view text;
    std::size_t pos = 0;
};

void skip_space(json_cursor *c) {
    while (c->pos < c->text.size()) {
        const char ch = c->text[c->pos];
        if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') {
            return;
        }
        ++c->pos;
    }
}

// the next character without consuming it, or NUL at the end
char peek(const json_cursor &c) {
    return c.pos < c.text.size() ? c.text[c.pos] : '\0';
}

bool consume(json_cursor *c, char ch) {
    if (peek(*c) != ch) {
        return false;
    }
    ++c->pos;
    return true;
}

bool consume_word(json_cursor *c, std::string_view word) {
    if (c->text.substr(c->pos, word.size()) != word) {
        return false;
    }
    c->pos += word.size();
    return true;
}

bool parse_hex4(json_cursor *c, u32 *out) {
    if (c->text.size() - c->pos < 4) {
        return false;
    }
    u32 value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const char ch = c->text[c->pos + i];
        u32 digit = 0;
        if (ch >= '0' && ch <= '9') {
            digit = static_cast<u32>(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
            digit = static_cast<u32>(ch - 'a' + 10);
        } else if (ch >= 'A' && ch <= 'F') {
            digit = static_cast<u32>(ch - 'A' + 10);
        } else {
            return false;
        }
        value = (value << 4) | digit;
    }
    c->pos += 4;
    *out = value;
    return true;
}

void append_utf8(std::string *out, u32 cp) {
    if (cp < 0x80) {
        out->push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out->push_back(static_cast<char>(0xc0 | (cp >> 6)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    } else if (cp < 0x10000) {
        out->push_back(static_cast<char>(0xe0 | (cp >> 12)));
        out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    } else {
        out->push_back(static_cast<char>(0xf0 | (cp >> 18)));
        out->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
        out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    }
}

// a \u escape after its backslash and u, joining a surrogate pair. a lone surrogate becomes
// U+FFFD, since UTF-8 can't encode it
bool parse_unicode_escape(json_cursor *c, std::string *out) {
    constexpr u32 REPLACEMENT = 0xfffd;
    u32 cp = 0;
    if (!parse_hex4(c, &cp)) {
        return false;
    }
    if (cp >= 0xd800 && cp <= 0xdbff && c->text.substr(c->pos, 2) == "\\u") {
        json_cursor low = *c;
        low.pos += 2;
        u32 second = 0;
        if (parse_hex4(&low, &second) && second >= 0xdc00 && second <= 0xdfff) {
            *c = low;
            append_utf8(out, 0x10000 + ((cp - 0xd800) << 10) + (second - 0xdc00));
            return true;
        }
    }
    append_utf8(out, cp >= 0xd800 && cp <= 0xdfff ? REPLACEMENT : cp);
    return true;
}

bool parse_string(json_cursor *c, std::string *out) {
    out->clear();
    if (!consume(c, '"')) {
        return false;
    }
    while (c->pos < c->text.size()) {
        const char ch = c->text[c->pos++];
        if (ch == '"') {
            return true;
        }
        if (ch != '\\') {
            out->push_back(ch);
            continue;
        }
        if (c->pos >= c->text.size()) {
            return false;
        }
        const char escape = c->text[c->pos++];
        switch (escape) {
            case '"':
            case '\\':
            case '/':
                out->push_back(escape);
                break;
            case 'b':
                out->push_back('\b');
                break;
            case 'f':
                out->push_back('\f');
                break;
            case 'n':
                out->push_back('\n');
                break;
            case 'r':
                out->push_back('\r');
                break;
            case 't':
                out->push_back('\t');
                break;
            case 'u':
                if (!parse_unicode_escape(c, out)) {
                    return false;
                }
                break;
            default:
                return false;
        }
    }
    return false;
}

bool skip_number(json_cursor *c) {
    const std::size_t start = c->pos;
    while (c->pos < c->text.size() &&
           std::string_view{"+-.eE0123456789"}.find(c->text[c->pos]) != std::string_view::npos) {
        ++c->pos;
    }
    return c->pos > start;
}

bool skip_value(json_cursor *c, u32 depth);

// the members or elements of an object or array after its opening bracket
bool skip_container(json_cursor *c, char close, bool members, u32 depth) {
    skip_space(c);
    if (consume(c, close)) {
        return true;
    }
    std::string key;
    for (;;) {
        if (members) {
            if (!parse_string(c, &key)) {
                return false;
            }
            skip_space(c);
            if (!consume(c, ':')) {
                return false;
            }
            skip_space(c);
        }
        if (!skip_value(c, depth + 1)) {
            return false;
        }
        skip_space(c);
        if (consume(c, close)) {
            return true;
        }
        if (!consume(c, ',')) {
            return false;
        }
        skip_space(c);
    }
}

bool skip_value(json_cursor *c, u32 depth) {
    if (depth > MAX_JSON_DEPTH) {
        return false;
    }
    std::string ignored;
    switch (peek(*c)) {
        case '"':
            return parse_string(c, &ignored);
        case '{':
            ++c->pos;
            return skip_container(c, '}', true, depth);
        case '[':
            ++c->pos;
            return skip_container(c, ']', false, depth);
        case 't':
            return consume_word(c, "true");
        case 'f':
            return consume_word(c, "false");
        case 'n':
            return consume_word(c, "null");
        default:
            return skip_number(c);
    }
}

// a plain integer, as mpv echoes request ids
bool parse_integer(json_cursor *c, s64 *out) {
    const bool negative = consume(c, '-');
    const std::size_t start = c->pos;
    s64 value = 0;
    while (c->pos < c->text.size() && c->text[c->pos] >= '0' && c->text[c->pos] <= '9') {
        if (c->pos - start >= 18) {
            return false;
        }
        value = value * 10 + (c->text[c->pos++] - '0');
    }
    if (c->pos == start) {
        return false;
    }
    *out = negative ? -value : value;
    return true;
}

bool parse_flag(json_cursor *c, bool *out) {
    if (consume_word(c, "true")) {
        *out = true;
        return true;
    }
    if (consume_word(c, "false")) {
        *out = false;
        return true;
    }
    return false;
}

// the members of an object after its opening brace, each value read by
// member(json_cursor *, std::string_view key), which returns false on malformed input
template<typename F>
bool parse_members(json_cursor *c, F &&member) {
    skip_space(c);
    if (consume(c, '}')) {
        return true;
    }
    std::string key;
    for (;;) {
        if (!parse_string(c, &key)) {
            return false;
        }
        skip_space(c);
        if (!consume(c, ':')) {
            return false;
        }
        skip_space(c);
        if (!member(c, std::string_view{key})) {
            return false;
        }
        skip_space(c);
        if (consume(c, '}')) {
            return true;
        }
        if (!consume(c, ',')) {
            return false;
        }
        skip_space(c);
    }
}

bool parse_playlist_entry(json_cursor *c, u32 depth, mpv_playlist_entry *out) {
    if (!consume(c, '{')) {
        return false;
    }
    return parse_members(c, [depth, out](json_cursor *m, std::string_view key) {
        const char next = peek(*m);
        if (key == "filename" && next == '"') {
            return parse_string(m, &out->filename);
        }
        if (key == "title" && next == '"') {
            return parse_string(m, &out->title);
        }
        if (key == "current" && (next == 't' || next == 'f')) {
            return parse_flag(m, &out->current);
        }
        if (key == "playing" && (next == 't' || next == 'f')) {
            return parse_flag(m, &out->playing);
        }
        return skip_value(m, depth + 1);
    });
}

// the elements of an array of playlist entries after its opening bracket
bool parse_playlist(json_cursor *c, u32 depth, std::vector<mpv_playlist_entry> *out) {
    skip_space(c);
    if (consume(c, ']')) {
        return true;
    }
    for (;;) {
        if (!parse_playlist_entry(c, depth + 1, &out->emplace_back())) {
            return false;
        }
        skip_space(c);
        if (consume(c, ']')) {
            return true;
        }
        if (!consume(c, ',')) {
            return false;
        }
        skip_space(c);
    }
}

enum class data_kind {
    none,
    string,
    boolean,
    playlist,
    other,
};

// the fields of one reply or event line that the client reads
struct reply final {
    bool has_request_id = false;
    s64 request_id = 0;
    std::string error; // empty when absent
    data_kind kind = data_kind::none;
    std::string text;
    bool flag = false;
    std::vector<mpv_playlist_entry> playlist;
};

bool parse_member(json_cursor *c, std::string_view key, reply *out) {
    if (key == "request_id" && (peek(*c) == '-' || (peek(*c) >= '0' && peek(*c) <= '9'))) {
        out->has_request_id = parse_integer(c, &out->request_id);
        return out->has_request_id;
    }
    if (key == "error" && peek(*c) == '"') {
        return parse_string(c, &out->error);
    }
    if (key == "data") {
        if (peek(*c) == '"') {
            out->kind = data_kind::string;
            return parse_string(c, &out->text);
        }
        if (parse_flag(c, &out->flag)) {
            out->kind = data_kind::boolean;
            return true;
        }
        // any other array, as in an event, is skipped like every other value
        if (peek(*c) == '[') {
            json_cursor attempt = *c;
            ++attempt.pos;
            if (parse_playlist(&attempt, 1, &out->playlist)) {
                *c = attempt;
                out->kind = data_kind::playlist;
                return true;
            }
            out->playlist.clear();
        }
        out->kind = data_kind::other;
    }
    return skip_value(c, 1);
}

bool parse_reply(std::string_view line, reply *out) {
    *out = reply{};
    json_cursor c{line};
    skip_space(&c);
    if (!consume(&c, '{')) {
        return false;
    }
    const bool parsed = parse_members(&c, [out](json_cursor *m, std::string_view key) {
        return parse_member(m, key, out);
    });
    if (!parsed) {
        return false;
    }
    skip_space(&c);
    return c.pos == line.size();
}

void append_json_string(std::string *out, std::string_view text) {
    constexpr std::string_view HEX = "0123456789abcdef";
    out->push_back('"');
    for (const char ch : text) {
        const u8 byte = static_cast<u8>(ch);
        if (ch == '"' || ch == '\\') {
            out->push_back('\\');
            out->push_back(ch);
        } else if (byte < 0x20) {
            out->append("\\u00");
            out->push_back(HEX[byte >> 4]);
            out->push_back(HEX[byte & 0xf]);
        } else {
            out->push_back(ch);
        }
    }
    out->push_back('"');
}

void append_command(std::string *out, std::span<const std::string_view> args, s64 request_id) {
    out->append("{\"command\":[");
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i > 0) {
            out->push_back(',');
        }
        append_json_string(out, args[i]);
    }
    out->append("],\"request_id\":");
    out->append(std::to_string(request_id));
    out->append("}\n");
}

// fills replies[i] with the reply to request id i + 1, skipping events and other lines
bool await_replies(connection *conn, std::span<reply> replies, std::string *cause) {
    std::size_t missing = replies.size();
    std::string line;
    reply parsed;
    while (missing > 0) {
        if (!read_line(conn, &line, cause)) {
            return false;
        }
        if (!parse_reply(line, &parsed)) {
            *cause = "mpv sent a malformed reply";
            return false;
        }
        if (!parsed.has_request_id || parsed.request_id < 1 || static_cast<u64>(parsed.request_id) > replies.size()) {
            continue;
        }
        reply &slot = replies[static_cast<std::size_t>(parsed.request_id - 1)];
        if (!slot.has_request_id) {
            --missing;
        }
        slot = std::move(parsed);
    }
    return true;
}

bool status_exchange(connection *conn, mpv_status *out, std::string *cause) {
    std::string request;
    const std::string_view title_command[] = {"get_property", "media-title"};
    const std::string_view pause_command[] = {"get_property", "pause"};
    const std::string_view playlist_command[] = {"get_property", "playlist"};
    append_command(&request, title_command, 1);
    append_command(&request, pause_command, 2);
    append_command(&request, playlist_command, 3);
    reply replies[3];
    if (!send_all(conn, request, cause) || !await_replies(conn, replies, cause)) {
        return false;
    }

    const reply &title = replies[0];
    if (title.error == SUCCESS && title.kind == data_kind::string) {
        out->has_title = true;
        out->title = title.text;
    } else if (title.error == "property unavailable") {
        out->has_title = false;
    } else {
        *cause = "mpv replied to get_property media-title with " + title.error;
        return false;
    }

    const reply &pause = replies[1];
    if (pause.error != SUCCESS || pause.kind != data_kind::boolean) {
        *cause = "mpv replied to get_property pause with " + pause.error;
        return false;
    }
    out->paused = pause.flag;

    reply &playlist = replies[2];
    if (playlist.error != SUCCESS || playlist.kind != data_kind::playlist) {
        *cause = "mpv replied to get_property playlist with " + playlist.error;
        return false;
    }
    out->playlist = std::move(playlist.playlist);
    return true;
}

bool command_exchange(connection *conn, std::span<const std::string_view> args, std::string *cause) {
    std::string request;
    append_command(&request, args, 1);
    reply replies[1];
    if (!send_all(conn, request, cause) || !await_replies(conn, replies, cause)) {
        return false;
    }
    if (replies[0].error != SUCCESS) {
        *cause =
            "mpv replied to " + std::string{args.empty() ? std::string_view{} : args[0]} + " with " + replies[0].error;
        return false;
    }
    return true;
}

steady_clock::time_point deadline_after(u32 timeout_ms) {
    return steady_clock::now() + std::chrono::milliseconds{timeout_ms};
}

} // namespace

mpv_ipc_result mpv_ipc_status(const std::string &socket, u32 timeout_ms, mpv_status *out, std::string *cause) {
    connection conn{-1, deadline_after(timeout_ms), {}};
    if (!open_connection(socket, conn.deadline, &conn.fd, cause)) {
        return mpv_ipc_result::unreachable;
    }
    const bool ok = status_exchange(&conn, out, cause);
    ::close(conn.fd);
    return ok ? mpv_ipc_result::ok : mpv_ipc_result::failed;
}

mpv_ipc_result mpv_ipc_command(
    const std::string &socket, u32 timeout_ms, std::span<const std::string_view> args, std::string *cause) {
    connection conn{-1, deadline_after(timeout_ms), {}};
    if (!open_connection(socket, conn.deadline, &conn.fd, cause)) {
        return mpv_ipc_result::unreachable;
    }
    const bool ok = command_exchange(&conn, args, cause);
    ::close(conn.fd);
    return ok ? mpv_ipc_result::ok : mpv_ipc_result::failed;
}

mpv_ipc_result mpv_ipc_quit(const std::string &socket, u32 timeout_ms, std::string *cause) {
    connection conn{-1, deadline_after(timeout_ms), {}};
    if (!open_connection(socket, conn.deadline, &conn.fd, cause)) {
        return mpv_ipc_result::unreachable;
    }
    std::string request;
    const std::string_view quit_command[] = {"quit"};
    append_command(&request, quit_command, 1);
    const bool sent = send_all(&conn, request, cause);
    ::close(conn.fd);
    if (!sent) {
        return mpv_ipc_result::failed;
    }

    // the exiting mpv removes its socket file, which must not hit a successor's socket
    const steady_clock::time_point deadline = deadline_after(timeout_ms);
    std::string probe_cause;
    for (;;) {
        int fd = -1;
        if (!open_connection(socket, deadline, &fd, &probe_cause)) {
            return mpv_ipc_result::ok;
        }
        ::close(fd);
        const steady_clock::time_point now = steady_clock::now();
        if (now >= deadline) {
            *cause = "mpv still accepts connections " + std::to_string(timeout_ms) + " ms after quit";
            return mpv_ipc_result::failed;
        }
        std::this_thread::sleep_for(std::min<steady_clock::duration>(QUIT_POLL_INTERVAL, deadline - now));
    }
}
