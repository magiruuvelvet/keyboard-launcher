#include "core/plugin_loader.h"

#include "core/str.h"
#include "core/utf8.h"

#include <fmt/format.h>

#include <string>
#include <string_view>
#include <utility>

namespace {

bool read_string(std::string_view field, kbl_str value, std::string *out, std::string *error) {
    if (value.len == 0) {
        out->clear();
        return true;
    }

    if (value.ptr == nullptr) {
        *error = fmt::format("descriptor {} is null with length {}", field, value.len);
        return false;
    }

    if (value.len > KBL_MAX_STR_LEN) {
        *error = fmt::format("descriptor {} is {} bytes long, the limit is {}", field, value.len, +KBL_MAX_STR_LEN);
        return false;
    }

    const std::string_view view = str_view(value);
    if (!utf8_valid(view)) {
        *error = fmt::format("descriptor {} is not valid UTF-8", field);
        return false;
    }

    out->assign(view);
    return true;
}

} // namespace

bool plugin_read_descriptor(const kbl_plugin *descriptor, plugin_info *out, std::string *error) {
    if (descriptor == nullptr) {
        *error = "the entry point returned no descriptor";
        return false;
    }

    if (descriptor->abi_version != KBL_ABI_VERSION) {
        *error = fmt::format("ABI version {}, the host requires {}", descriptor->abi_version, +KBL_ABI_VERSION);
        return false;
    }

    const char *missing = descriptor->create == nullptr    ? "create"
                          : descriptor->destroy == nullptr ? "destroy"
                          : descriptor->query == nullptr   ? "query"
                          : descriptor->invoke == nullptr  ? "invoke"
                                                           : nullptr;

    if (missing != nullptr) {
        *error = fmt::format("descriptor has no {} function", missing);
        return false;
    }

    plugin_info info;
    if (!read_string("id", descriptor->id, &info.id, error) ||
        !read_string("name", descriptor->name, &info.name, error) ||
        !read_string("description", descriptor->description, &info.description, error)) {
        return false;
    }

    *out = std::move(info);
    return true;
}
