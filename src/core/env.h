#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct env_original final {
    std::string name;
    std::string value;
    bool was_set = false;
};

// variables the host overrode on itself, with their values from before the first override
struct env_snapshot final {
    std::vector<env_original> originals;
};

const env_original *env_find_original(const env_snapshot &snapshot, std::string_view name);

// records the original value of name unless already recorded, then sets it to value.
// call before any thread starts
bool env_override(env_snapshot *snapshot, const char *name, const char *value);

// "NAME=value" entries of environ_list, a null-terminated array, with every overridden variable
// restored to its original value or left out if it was unset. entries without '=' are dropped
std::vector<std::string> env_child_entries(const env_snapshot &snapshot, const char *const *environ_list);

// env_child_entries of the process environment, which nothing modifies after startup
std::vector<std::string> env_child_environment(const env_snapshot &snapshot);

// the value of the first "NAME=value" entry for name. nullopt when no entry has it
std::optional<std::string_view> env_entry_value(std::span<const std::string> entries, std::string_view name);
