#include "ui/result_rows.h"

#include <algorithm>
#include <cmath>

namespace {

void push(std::vector<result_row> *out, row_kind kind, u32 instance, u32 index, u32 count) {
    out->push_back(result_row{kind, instance, index, count});
}

bool is_item_row(const result_row &row) {
    return row.kind == row_kind::list_item || row.kind == row_kind::grid_row;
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

bool rows_find_selected(std::span<const result_row> rows, const selection &s, u32 *out) {
    if (!s.active) {
        return false;
    }
    for (u32 i = 0; i < rows.size(); ++i) {
        const result_row &row = rows[i];
        if (is_item_row(row) && row.instance == s.instance && s.item >= row.index && s.item - row.index < row.count) {
            *out = i;
            return true;
        }
    }
    return false;
}

void rows_visible_items(
    std::span<const result_row> rows, std::span<const int> heights, f64 top, f64 bottom, u32 instance,
    std::vector<u32> *out) {
    out->clear();
    f64 y = 0;
    const std::size_t count = std::min(rows.size(), heights.size());
    for (std::size_t i = 0; i < count && y < bottom; ++i) {
        const result_row &row = rows[i];
        const f64 end = y + heights[i];
        if (end > top && is_item_row(row) && row.instance == instance) {
            for (u32 item = row.index; item - row.index < row.count; ++item) {
                out->push_back(item);
            }
        }
        y = end;
    }
}

bool rows_item_at(const result_row &row, const rows_hit_layout &layout, f64 x, f64 y, u32 *item) {
    if (y < 0 || y >= layout.height || x < 0 || x >= layout.width) {
        return false;
    }
    switch (row.kind) {
        case row_kind::list_item:
            if (x < layout.list_margin || x >= layout.width - layout.list_margin) {
                return false;
            }
            *item = row.index;
            return true;
        case row_kind::grid_row: {
            const f64 step = layout.cell_width + layout.grid_gap;
            const f64 into = x - layout.grid_margin;
            if (into < 0 || step <= 0 || y >= layout.cell_height) {
                return false;
            }
            const f64 column = std::floor(into / step);
            if (column >= static_cast<f64>(row.count) || into - column * step >= layout.cell_width) {
                return false;
            }
            *item = row.index + static_cast<u32>(column);
            return true;
        }
        case row_kind::header:
        case row_kind::diagnostic:
        default:
            return false;
    }
}

u32 rows_grid_columns(u32 inner_width, u32 min_cell_width, u32 gap) {
    const u64 step = static_cast<u64>(std::max(min_cell_width, 1u)) + gap;
    return static_cast<u32>(std::max<u64>((static_cast<u64>(inner_width) + gap) / step, 1));
}

bool rows_scroll_thumb(f64 content, f64 viewport, f64 offset, s32 track, s32 min_length, rows_thumb *out) {
    if (!(content > viewport) || !(viewport > 0) || track <= 0) {
        return false;
    }
    const f64 fitted = std::round(static_cast<f64>(track) * viewport / content);
    const s32 length = std::clamp(static_cast<s32>(fitted), std::min(std::max(min_length, 1), track), track);
    // an offset past either end, as the view reports while it relayouts, pins the thumb there
    const f64 ratio = offset / (content - viewport);
    const f64 at = ratio > 0 ? std::min(ratio, 1.0) : 0.0;
    out->length = length;
    out->y = static_cast<s32>(std::round(at * static_cast<f64>(track - length)));
    return true;
}
