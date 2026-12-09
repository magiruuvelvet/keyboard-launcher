#include "ui/result_rows.h"

#include <algorithm>

namespace {

void push(std::vector<result_row> *out, row_kind kind, u32 instance, u32 index, u32 count) {
    out->push_back(result_row{kind, instance, index, count});
}

} // namespace

void rows_build(
    std::span<const std::string> host_diagnostics, selection_sections sections, u32 columns,
    std::vector<result_row> *out) {
    out->clear();
    if (!host_diagnostics.empty()) {
        push(out, row_kind::header, ROWS_HOST, 0, 1);
        for (u32 i = 0; i < host_diagnostics.size(); ++i) {
            push(out, row_kind::diagnostic, ROWS_HOST, i, 1);
        }
    }

    const u32 width = std::max(columns, 1u);
    for (u32 instance = 0; instance < sections.size(); ++instance) {
        const section *s = sections[instance];
        if (s == nullptr || results_section_empty(*s)) {
            continue;
        }
        push(out, row_kind::header, instance, 0, 1);
        for (u32 i = 0; i < s->diagnostics.size(); ++i) {
            push(out, row_kind::diagnostic, instance, i, 1);
        }
        const u32 count = static_cast<u32>(s->items.size());
        if (s->layout == section_layout::grid) {
            for (u32 first = 0; first < count; first += width) {
                push(out, row_kind::grid_row, instance, first, std::min(width, count - first));
            }
        } else {
            for (u32 i = 0; i < count; ++i) {
                push(out, row_kind::list_item, instance, i, 1);
            }
        }
    }
}

std::string rows_problems_header(u32 count) {
    return std::to_string(count) + (count == 1 ? " problem" : " problems");
}

bool rows_find_selected(std::span<const result_row> rows, const selection &s, u32 *out) {
    if (!s.active) {
        return false;
    }
    for (u32 i = 0; i < rows.size(); ++i) {
        const result_row &row = rows[i];
        const bool item_row = row.kind == row_kind::list_item || row.kind == row_kind::grid_row;
        if (item_row && row.instance == s.instance && s.item >= row.index && s.item - row.index < row.count) {
            *out = i;
            return true;
        }
    }
    return false;
}

u32 rows_grid_columns(u32 inner_width, u32 min_cell_width, u32 gap) {
    const u64 step = static_cast<u64>(std::max(min_cell_width, 1u)) + gap;
    return static_cast<u32>(std::max<u64>((static_cast<u64>(inner_width) + gap) / step, 1));
}
