#include "core/ipc.h"

#include "core/log.h"

#include <fmt/format.h>

namespace {

struct command_name final {
    std::string_view word;
    ipc_command command;
};

constexpr command_name COMMANDS[] = {
    {"toggle", ipc_command::toggle},
    {"show", ipc_command::show},
    {"hide", ipc_command::hide},
    {"reload", ipc_command::reload},
    {"quit", ipc_command::quit},
};

constexpr std::string_view REPLY_OK = "ok\n";
constexpr std::string_view REPLY_ERROR = "error ";

// keeps the count far from overflow. no host reports that many diagnostics
constexpr std::size_t MAX_COUNT_DIGITS = 9;

bool all_digits(std::string_view text) {
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    return true;
}

// a header line without its newline that may still grow into "ok" or "error <count>"
bool header_prefix(std::string_view data) {
    if (REPLY_OK.starts_with(data) || REPLY_ERROR.starts_with(data)) {
        return true;
    }
    if (!data.starts_with(REPLY_ERROR)) {
        return false;
    }
    const std::string_view digits = data.substr(REPLY_ERROR.size());
    return digits.size() <= MAX_COUNT_DIGITS && all_digits(digits) && !digits.starts_with('0');
}

bool parse_count(std::string_view digits, u32 *out) {
    if (digits.empty() || digits.size() > MAX_COUNT_DIGITS || !all_digits(digits) || digits.starts_with('0')) {
        return false;
    }
    u32 count = 0;
    for (const char c : digits) {
        count = count * 10 + static_cast<u32>(c - '0');
    }
    *out = count;
    return true;
}

} // namespace

bool ipc_parse_command(std::string_view word, ipc_command *out) {
    for (const command_name &entry : COMMANDS) {
        if (entry.word == word) {
            *out = entry.command;
            return true;
        }
    }
    return false;
}

std::string_view ipc_command_word(ipc_command command) {
    for (const command_name &entry : COMMANDS) {
        if (entry.command == command) {
            return entry.word;
        }
    }
    return "unknown";
}

std::string ipc_format_reply(std::span<const std::string> diagnostics) {
    if (diagnostics.empty()) {
        return std::string{REPLY_OK};
    }
    std::string out = fmt::format("{}{}\n", REPLY_ERROR, diagnostics.size());
    for (const std::string &diagnostic : diagnostics) {
        log_append_escaped(&out, diagnostic);
        out += '\n';
    }
    return out;
}

ipc_reply_status ipc_parse_reply(std::string_view data, std::vector<std::string> *diagnostics) {
    diagnostics->clear();
    const std::size_t header_end = data.find('\n');
    if (header_end == std::string_view::npos) {
        return header_prefix(data) ? ipc_reply_status::incomplete : ipc_reply_status::malformed;
    }

    const std::string_view header = data.substr(0, header_end);
    std::string_view rest = data.substr(header_end + 1);
    if (header == REPLY_OK.substr(0, REPLY_OK.size() - 1)) {
        return rest.empty() ? ipc_reply_status::ok : ipc_reply_status::malformed;
    }

    u32 count = 0;
    if (!header.starts_with(REPLY_ERROR) || !parse_count(header.substr(REPLY_ERROR.size()), &count)) {
        return ipc_reply_status::malformed;
    }
    for (u32 i = 0; i < count; ++i) {
        const std::size_t end = rest.find('\n');
        if (end == std::string_view::npos) {
            diagnostics->clear();
            return ipc_reply_status::incomplete;
        }
        diagnostics->emplace_back(rest.substr(0, end));
        rest.remove_prefix(end + 1);
    }
    if (!rest.empty()) {
        diagnostics->clear();
        return ipc_reply_status::malformed;
    }
    return ipc_reply_status::error;
}
