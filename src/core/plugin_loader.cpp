#include "core/plugin_loader.h"

#include "core/str.h"

#include <fmt/format.h>

#include <string>
#include <string_view>
#include <utility>

namespace {

bool read_string(std::string_view field, kbl_str value, std::string *out, std::string *error) {
    const str_status status = str_copy(value, out);
    if (status != str_status::ok) {
        *error = str_status_message(fmt::format("descriptor {}", field), value, status);
        return false;
    }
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
