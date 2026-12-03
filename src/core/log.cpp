#include "core/log.h"

#include "core/types.h"

#include <cstdio>
#include <mutex>

namespace {

std::mutex log_mutex;

} // namespace

void log_append_escaped(std::string *out, std::string_view text) {
    constexpr char HEX[] = "0123456789abcdef";
    for (const char c : text) {
        const u8 byte = static_cast<u8>(c);
        if (byte < 0x20 || byte == 0x7f) {
            *out += "\\x";
            *out += HEX[byte >> 4];
            *out += HEX[byte & 0xf];
        } else {
            *out += c;
        }
    }
}

void log_format_line(std::string *out, std::string_view tag, std::string_view message) {
    *out += "keyboard-launcher: ";
    if (!tag.empty()) {
        log_append_escaped(out, tag);
        *out += ": ";
    }
    log_append_escaped(out, message);
    *out += '\n';
}

void log_write(std::string_view tag, std::string_view message) {
    std::string line;
    log_format_line(&line, tag, message);
    const std::lock_guard<std::mutex> lock{log_mutex};
    std::fwrite(line.data(), 1, line.size(), stderr);
    std::fflush(stderr);
}
