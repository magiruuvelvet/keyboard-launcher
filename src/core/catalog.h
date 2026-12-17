#pragma once

#include "core/config.h"
#include "core/types.h"

#include <mutex>
#include <string>
#include <string_view>
#include <vector>

// one configured instance as the builtin help command lists it
struct catalog_entry final {
    std::string name;
    std::string title;
    // the descriptor's or privileged plugin's, the configured plugin value without a name
    std::string plugin;
    std::string plugin_value; // instances[].plugin as configured
    // empty without a descriptor or an accepting privileged plugin, like description and domain
    std::string description;
    std::string domain;  // translates plugin and description
    std::string failure; // non-empty for a disabled instance
    std::vector<config_trigger> triggers;
};

// written by the host on the main thread, read by privileged plugins on any thread
class Catalog final {
    mutable std::mutex mutex;
    std::vector<catalog_entry> entries;

public:
    explicit Catalog() = default;

    void replace(std::vector<catalog_entry> entries);

    // ignored for an index past the end
    void set_failure(u32 index, std::string_view failure);

    std::vector<catalog_entry> snapshot() const;

    Catalog(const Catalog &) = delete;
    Catalog &operator=(const Catalog &) = delete;
};
