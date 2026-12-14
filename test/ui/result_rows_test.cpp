#include "core/results.h"
#include "core/types.h"
#include "test_results.h"
#include "ui/result_rows.h"

#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>

#include <string>
#include <vector>

namespace {

// one token per row: "h<instance>" header, "d<instance>.<index>" diagnostic, "l<instance>.<index>"
// list item, "g<instance>.<first>+<count>" grid row. the host section's instance is "!"
std::string render(
    const std::vector<std::string> &host_diagnostics, const std::vector<section> &sections, u32 columns) {
    std::vector<const section *> views;
    for (const section &s : sections) {
        views.push_back(&s);
    }
    std::vector<result_row> rows;
    rows_build(host_diagnostics, views, columns, &rows);

    std::string out;
    for (const result_row &row : rows) {
        const std::string instance = row.instance == ROWS_HOST ? "!" : std::to_string(row.instance);
        if (!out.empty()) {
            out += ' ';
        }
        switch (row.kind) {
            case row_kind::header:
                out += fmt::format("h{}", instance);
                break;
            case row_kind::diagnostic:
                out += fmt::format("d{}.{}", instance, row.index);
                break;
            case row_kind::list_item:
                out += fmt::format("l{}.{}", instance, row.index);
                break;
            case row_kind::grid_row:
                out += fmt::format("g{}.{}+{}", instance, row.index, row.count);
                break;
            default:
                out += "?";
                break;
        }
    }
    return out;
}

} // namespace

TEST_CASE("result rows: host diagnostics are a pinned section above all others", "[result_rows]") {
    std::vector<section> sections(2);
    test_fill_section(&sections[1], "b", 1);

    CHECK(render({"bad key", "bad regex"}, sections, 4) == "h! d!.0 d!.1 h1 l1.0");
    CHECK(render({}, sections, 4) == "h1 l1.0");
    CHECK(render({"only"}, {}, 4) == "h! d!.0");
}

TEST_CASE("result rows: non-empty sections in instance order, diagnostics before items", "[result_rows]") {
    std::vector<section> sections(4);
    test_fill_section(&sections[0], "a", 2, 1);
    test_fill_section(&sections[2], "c", 0, 2);
    results_reset(&sections[3], 1); // selected, nothing arrived yet

    CHECK(render({}, sections, 4) == "h0 d0.0 l0.0 l0.1 h2 d2.0 d2.1");
}

TEST_CASE("result rows: a grid section fills rows of columns items, the last one may be shorter", "[result_rows]") {
    std::vector<section> sections(2);
    test_fill_section(&sections[0], "g", 7, 1);
    sections[0].layout = section_layout::grid;
    test_fill_section(&sections[1], "l", 1);

    CHECK(render({}, sections, 3) == "h0 d0.0 g0.0+3 g0.3+3 g0.6+1 h1 l1.0");
    CHECK(render({}, sections, 7) == "h0 d0.0 g0.0+7 h1 l1.0");
}

TEST_CASE("result rows: visible items are the instance's items of every row overlapping the range", "[result_rows]") {
    // y ranges: h0 0-10, l0.0 10-30, l0.1 30-50, h1 50-60, g1.0+3 60-110, g1.3+2 110-160
    const std::vector<result_row> rows = {
        {row_kind::header, 0, 0, 1},
        {row_kind::list_item, 0, 0, 1},
        {row_kind::list_item, 0, 1, 1},
        {row_kind::header, 1, 0, 1},
        {row_kind::grid_row, 1, 0, 3},
        {row_kind::grid_row, 1, 3, 2},
    };
    const std::vector<int> heights = {10, 20, 20, 10, 50, 50};
    const auto visible = [&](f64 top, f64 bottom, u32 instance) {
        std::vector<u32> out = {99};
        rows_visible_items(rows, heights, top, bottom, instance, &out);
        return out;
    };

    CHECK(visible(0, 40, 0) == std::vector<u32>{0, 1});
    // touching a row's edge is not overlapping it
    CHECK(visible(30, 60, 0) == std::vector<u32>{1});
    CHECK(visible(0, 60, 1).empty());
    // a grid row contributes all of its cells
    CHECK(visible(-50, 300, 1) == std::vector<u32>{0, 1, 2, 3, 4});
    CHECK(visible(115, 300, 1) == std::vector<u32>{3, 4});
}

TEST_CASE("result rows: a click hits an item, never a header, a diagnostic or empty space", "[result_rows]") {
    rows_hit_layout layout;
    layout.width = 400;
    layout.height = 50;
    layout.list_margin = 6;
    layout.grid_margin = 10;
    layout.cell_width = 100;
    layout.cell_height = 44;
    layout.grid_gap = 4;

    const auto hit = [&](const result_row &row, f64 x, f64 y) -> s64 {
        u32 item = 0;
        return rows_item_at(row, layout, x, y, &item) ? static_cast<s64>(item) : -1;
    };

    const result_row header{row_kind::header, 0, 0, 1};
    const result_row diagnostic{row_kind::diagnostic, 0, 0, 1};
    const result_row list{row_kind::list_item, 0, 7, 1};
    const result_row grid{row_kind::grid_row, 1, 3, 2};

    CHECK(hit(header, 200, 20) == -1);
    CHECK(hit(diagnostic, 200, 20) == -1);

    CHECK(hit(list, 6, 0) == 7);
    CHECK(hit(list, 393, 49) == 7);
    CHECK(hit(list, 5, 20) == -1);
    CHECK(hit(list, 394, 20) == -1);
    CHECK(hit(list, 200, 50) == -1);

    // cells at x 10-110 and 114-214, a shorter row leaves the rest empty
    CHECK(hit(grid, 10, 0) == 3);
    CHECK(hit(grid, 109, 43) == 3);
    CHECK(hit(grid, 112, 20) == -1);
    CHECK(hit(grid, 114, 20) == 4);
    CHECK(hit(grid, 9, 20) == -1);
    CHECK(hit(grid, 250, 20) == -1);
    CHECK(hit(grid, 50, 44) == -1);
}

TEST_CASE("result rows: the scroll thumb shows only on overflow and spans the track's ends", "[result_rows]") {
    const auto thumb = [](f64 content, f64 viewport, f64 offset, s32 track, s32 min_length) -> rows_thumb {
        rows_thumb out{-1, -1};
        return rows_scroll_thumb(content, viewport, offset, track, min_length, &out) ? out : rows_thumb{-1, -1};
    };

    CHECK(thumb(100, 100, 0, 100, 10) == rows_thumb{-1, -1});
    CHECK(thumb(50, 100, 0, 100, 10) == rows_thumb{-1, -1});
    CHECK(thumb(400, 100, 0, 0, 10) == rows_thumb{-1, -1});

    // a quarter of the content in view takes a quarter of the track
    CHECK(thumb(400, 100, 0, 100, 10) == rows_thumb{0, 25});
    CHECK(thumb(400, 100, 150, 100, 10) == rows_thumb{38, 25});
    CHECK(thumb(400, 100, 300, 100, 10) == rows_thumb{75, 25});

    // the minimum length still reaches the bottom at the last offset, and never exceeds the track
    CHECK(thumb(10000, 100, 0, 100, 20) == rows_thumb{0, 20});
    CHECK(thumb(10000, 100, 9900, 100, 20) == rows_thumb{80, 20});
    CHECK(thumb(10000, 100, 0, 10, 20) == rows_thumb{0, 10});

    // offsets past either end pin the thumb there
    CHECK(thumb(400, 100, -30, 100, 10) == rows_thumb{0, 25});
    CHECK(thumb(400, 100, 900, 100, 10) == rows_thumb{75, 25});
}
