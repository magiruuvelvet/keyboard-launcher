#pragma once

#include "core/plugin_abi.h"

#include <string_view>

inline kbl_str str_from(std::string_view view) {
    return kbl_str{view.data(), view.size()};
}

inline std::string_view str_view(kbl_str str) {
    return std::string_view{str.ptr, str.len};
}
