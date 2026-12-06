#pragma once

#include "core/plugin_abi.h"

#include <string>
#include <string_view>

constexpr kbl_str str_from(std::string_view view) {
    return kbl_str{view.data(), view.size()};
}

constexpr std::string_view str_view(kbl_str str) {
    return std::string_view{str.ptr, str.len};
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
