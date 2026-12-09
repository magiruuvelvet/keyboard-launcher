#pragma once

#include "core/results.h"
#include "core/types.h"

#include <fmt/format.h>

#include <string_view>
#include <utility>

// appends count items keyed "<prefix><index>" and a number of diagnostics. a section without a
// generation is started at generation 1
inline void test_fill_section(section *s, std::string_view prefix, u32 count, u32 diagnostics = 0) {
    if (s->generation == 0) {
        results_reset(s, 1);
    }
    section_updates updates;
    updates.generation = s->generation;
    for (u32 i = 0; i < count; ++i) {
        result_item item;
        item.key = fmt::format("{}{}", prefix, s->items.size() + i);
        item.title = item.key;
        updates.items.push_back(std::move(item));
    }
    for (u32 i = 0; i < diagnostics; ++i) {
        updates.diagnostics.push_back("note");
    }
    section_change change;
    results_apply(s, &updates, &change);
}
