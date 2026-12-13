#include "core/filter.h"

#include "core/plugin_abi.h"
#include "core/types.h"

#include <cstddef>
#include <string_view>

namespace {

bool ascii_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

char ascii_lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

// plugin strings may carry a null pointer with a length
std::string_view safe_view(kbl_str str) {
    return str.ptr != nullptr ? std::string_view{str.ptr, str.len} : std::string_view{};
}

bool contains_folded(std::string_view text, std::string_view term) {
    if (term.size() > text.size()) {
        return false;
    }
    for (std::size_t start = 0; start + term.size() <= text.size(); ++start) {
        std::size_t i = 0;
        while (i < term.size() && ascii_lower(text[start + i]) == ascii_lower(term[i])) {
            ++i;
        }
        if (i == term.size()) {
            return true;
        }
    }
    return false;
}

} // namespace

bool filter_match(kbl_str filter, const kbl_str *fields, u32 count) {
    const std::string_view text = safe_view(filter);
    if (fields == nullptr) {
        count = 0;
    }
    std::size_t pos = 0;
    while (pos < text.size()) {
        if (ascii_space(text[pos])) {
            ++pos;
            continue;
        }
        std::size_t end = pos;
        while (end < text.size() && !ascii_space(text[end])) {
            ++end;
        }

        const std::string_view term = text.substr(pos, end - pos);
        bool found = false;
        for (u32 i = 0; i < count && !found; ++i) {
            found = contains_folded(safe_view(fields[i]), term);
        }
        if (!found) {
            return false;
        }
        pos = end;
    }
    return true;
}
