#pragma once

#include "core/plugin_abi.h"
#include "core/types.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

constexpr kbl_str str_from(std::string_view view) {
    return kbl_str{view.data(), view.size()};
}

constexpr std::string_view str_view(kbl_str str) {
    return std::string_view{str.ptr, str.len};
}

constexpr bool str_ascii_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

constexpr bool str_ascii_digit(char c) {
    return c >= '0' && c <= '9';
}

// without leading and trailing ASCII whitespace
constexpr std::string_view str_trim(std::string_view text) {
    while (!text.empty() && str_ascii_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && str_ascii_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

// a plugin's single-form message through the host's translate service. empty where the host
// refuses the message
inline std::string str_translate(
    const kbl_host *host, kbl_instance *instance, std::string_view text, std::span<const kbl_arg> args = {}) {
    kbl_message message{};
    message.singular = str_from(text);
    message.args = args.data();
    message.arg_count = static_cast<u32>(args.size());
    const std::size_t len = host->translate(instance, &message, nullptr, 0);
    std::string out(len, '\0');
    if (len > 0) {
        // the NUL lands on the terminator std::string keeps past its size
        host->translate(instance, &message, out.data(), len + 1);
    }
    return out;
}

enum class str_status {
    ok,
    null_with_length,
    too_long,
    invalid_utf8,
};

// copies a plugin string after checking its pointer and its length against KBL_MAX_STR_LEN, then
// validates UTF-8 on the copy rather than rereading plugin memory. an empty value clears out
str_status str_copy(kbl_str value, std::string *out);

// "<field> is null with length N", "<field> is N bytes long, the limit is M" or "<field> is not
// valid UTF-8"
std::string str_status_message(std::string_view field, kbl_str value, str_status status);
