#include "core/env.h"

const env_original *env_find_original(const env_snapshot &snapshot, std::string_view name) {
    for (const env_original &original : snapshot.originals) {
        if (original.name == name) {
            return &original;
        }
    }
    return nullptr;
}

std::vector<std::string> env_child_entries(const env_snapshot &snapshot, const char *const *environ_list) {
    std::vector<std::string> entries;
    for (const char *const *it = environ_list; it != nullptr && *it != nullptr; ++it) {
        const std::string_view entry{*it};
        const std::size_t equals = entry.find('=');
        if (equals == std::string_view::npos) {
            continue;
        }
        if (env_find_original(snapshot, entry.substr(0, equals)) == nullptr) {
            entries.emplace_back(entry);
        }
    }
    for (const env_original &original : snapshot.originals) {
        if (original.was_set) {
            entries.push_back(original.name + '=' + original.value);
        }
    }
    return entries;
}

std::optional<std::string_view> env_entry_value(std::span<const std::string> entries, std::string_view name) {
    for (const std::string &entry : entries) {
        const std::string_view view{entry};
        if (view.size() > name.size() && view.starts_with(name) && view[name.size()] == '=') {
            return view.substr(name.size() + 1);
        }
    }
    return std::nullopt;
}
