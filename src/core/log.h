#pragma once

#include <fmt/format.h>

#include <string>
#include <string_view>
#include <utility>

// appends text with every control byte escaped as \xNN
void log_append_escaped(std::string *out, std::string_view text);

// appends "keyboard-launcher: <tag>: <message>\n", leaving out "<tag>: " when tag is empty.
// control bytes are escaped as \xNN, which keeps every message on one line
void log_format_line(std::string *out, std::string_view tag, std::string_view message);

// one line to stderr. callable from any thread, lines never interleave
void log_write(std::string_view tag, std::string_view message);

template<typename... Args>
void log_print(std::string_view tag, fmt::format_string<Args...> format, Args &&...args) {
    log_write(tag, fmt::format(format, std::forward<Args>(args)...));
}

#ifdef KBD_LAUNCHER_DEBUG
constexpr bool LOG_DEBUG = true;
#else
constexpr bool LOG_DEBUG = false;
#endif

template<typename... Args>
void log_debug([[maybe_unused]] fmt::format_string<Args...> format, [[maybe_unused]] Args &&...args) {
    if constexpr (LOG_DEBUG) {
        log_write("debug", fmt::format(format, std::forward<Args>(args)...));
    }
}
