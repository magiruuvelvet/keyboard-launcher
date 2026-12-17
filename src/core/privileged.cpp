#include "core/privileged.h"

#include <fmt/format.h>

#include <string>
#include <string_view>

const privileged_plugin *privileged_find(privileged_table table, std::string_view value) {
    for (const privileged_plugin *plugin : table) {
        for (const std::string_view root : plugin->roots) {
            if (value.starts_with(root) && (value.size() == root.size() || value[root.size()] == '.')) {
                return plugin;
            }
        }
    }
    return nullptr;
}

bool privileged_check_rest(std::string_view value, std::string *error) {
    // roots contain no '.', which leaves the first one ending "<root>."
    if (value.find('.') + 1 == value.size()) {
        *error = fmt::format("'{}' needs a name after the '.'", value);
        return false;
    }
    return true;
}
