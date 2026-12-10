#pragma once

#include "core/config.h"
#include "core/types.h"

#include <mutex>
#include <string>
#include <string_view>
#include <vector>

// one configured instance as the help builtin lists it
struct catalog_entry final {
    std::string name;
    std::string title;
    std::string plugin;      // the descriptor name, else the configured plugin value
    std::string description; // empty without a descriptor
    std::string domain;      // translates plugin and description, empty without a descriptor
    std::string failure;     // non-empty for a disabled instance
    std::vector<config_trigger> triggers;
};

// written by the host on the main thread, read by builtin workers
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
