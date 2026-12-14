#include "plugins/pass/pass_entry.h"

#include <algorithm>
#include <cstddef>

pass_entry pass_entry_make(
    std::string_view key, std::string_view label, std::span<const pass_attribute> attributes,
    const pass_username_rules &rules) {
    const auto value_of = [attributes](std::string_view name) {
        for (const pass_attribute &attribute : attributes) {
            if (attribute.name == name) {
                return attribute.value;
            }
        }
        return std::string_view{};
    };

    pass_entry entry;
    entry.key = key;

    std::string_view path = value_of("Path");
    if (path.starts_with('/')) {
        path.remove_prefix(1);
    }

    // the host refuses an item without a title
    entry.title = !path.empty() ? path : !label.empty() ? label : key;

    const std::size_t slash = label.rfind('/');
    const std::string_view label_name = slash == std::string_view::npos ? label : label.substr(slash + 1);

    for (const std::string &name : rules.attributes) {
        const std::string_view value = value_of(name);
        if (!value.empty() && !(rules.skip_label_name && value == label_name)) {
            entry.username = value;
            break;
        }
    }

    return entry;
}

void pass_entries_sort(std::vector<pass_entry> *entries) {
    std::sort(entries->begin(), entries->end(), [](const pass_entry &a, const pass_entry &b) {
        return a.title != b.title ? a.title < b.title : a.key < b.key;
    });
}
