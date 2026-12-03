#include "core/str.h"

#include "core/utf8.h"

#include <fmt/format.h>

str_status str_copy(kbl_str value, std::string *out) {
    if (value.len == 0) {
        out->clear();
        return str_status::ok;
    }
    if (value.ptr == nullptr) {
        return str_status::null_with_length;
    }
    if (value.len > KBL_MAX_STR_LEN) {
        return str_status::too_long;
    }

    out->assign(value.ptr, value.len);
    return utf8_valid(*out) ? str_status::ok : str_status::invalid_utf8;
}

std::string str_status_message(std::string_view field, kbl_str value, str_status status) {
    switch (status) {
        case str_status::null_with_length:
            return fmt::format("{} is null with length {}", field, value.len);
        case str_status::too_long:
            return fmt::format("{} is {} bytes long, the limit is {}", field, value.len, +KBL_MAX_STR_LEN);
        case str_status::invalid_utf8:
            return fmt::format("{} is not valid UTF-8", field);
        case str_status::ok:
        default:
            return fmt::format("{} is valid", field);
    }
}
