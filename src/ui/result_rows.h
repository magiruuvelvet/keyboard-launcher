#pragma once

#include "core/results.h"
#include "core/selection.h"
#include "core/types.h"

#include <span>
#include <string>
#include <vector>

// the flat row list of the result area. Qt-free, the model maps it to delegates

enum class row_kind {
    header,
    diagnostic,
    list_item,
    grid_row,
};

// instance of the rows of the pinned host diagnostics section
constexpr u32 ROWS_HOST = 0xffffffffu;

struct result_row final {
    row_kind kind = row_kind::header;
    u32 instance = 0;
    u32 index = 0; // diagnostic, item, or first item of a grid row
    u32 count = 0; // items of a grid row, 1 for every other kind

    bool operator==(const result_row &) const = default;
};

// the pinned host diagnostics section, then every non-empty section in instance order: a header,
// its diagnostics, then one row per list item or per columns grid items
void rows_build(
    std::span<const std::string> host_diagnostics, selection_sections sections, u32 columns,
    std::vector<result_row> *out);

// the row holding the selected item, or false
bool rows_find_selected(std::span<const result_row> rows, const selection &s, u32 *out);

// the items of instance whose rows overlap [top, bottom), in display order. rows are stacked from
// y 0 with the given heights
void rows_visible_items(
    std::span<const result_row> rows, std::span<const int> heights, f64 top, f64 bottom, u32 instance,
    std::vector<u32> *out);

// a row's layout as the delegates draw it, in the row's own coordinates
struct rows_hit_layout final {
    f64 width = 0;       // of the row
    f64 height = 0;      // of the row
    f64 list_margin = 0; // left and right of a list item
    f64 grid_margin = 0; // left of the first cell
    f64 cell_width = 0;
    f64 cell_height = 0; // the rest of a grid row's height is the gap below its cells
    f64 grid_gap = 0;    // between cells
};

// the item under the point (x, y) of a row. false over a header, a diagnostic and empty space
bool rows_item_at(const result_row &row, const rows_hit_layout &layout, f64 x, f64 y, u32 *item);

// grid columns that fit inner_width with cells of at least min_cell_width, at least 1
u32 rows_grid_columns(u32 inner_width, u32 min_cell_width, u32 gap);

// the scroll indicator's thumb, in track coordinates
struct rows_thumb final {
    s32 y = 0;
    s32 length = 0;

    bool operator==(const rows_thumb &) const = default;
};

// the thumb for a viewport scrolled offset down from the top of taller content, on a track that
// long. false when the content fits the viewport or the track is empty
bool rows_scroll_thumb(f64 content, f64 viewport, f64 offset, s32 track, s32 min_length, rows_thumb *out);
