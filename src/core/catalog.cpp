#include "core/catalog.h"

#include <utility>

void Catalog::replace(std::vector<catalog_entry> entries) {
    const std::lock_guard<std::mutex> lock{this->mutex};
    this->entries = std::move(entries);
}

void Catalog::set_failure(u32 index, std::string_view failure) {
    const std::lock_guard<std::mutex> lock{this->mutex};
    if (index < this->entries.size()) {
        this->entries[index].failure.assign(failure);
    }
}

std::vector<catalog_entry> Catalog::snapshot() const {
    const std::lock_guard<std::mutex> lock{this->mutex};
    return this->entries;
}
