#include "ui/menu_place.h"

#include <catch2/catch_test_macros.hpp>

namespace {

constexpr s32 MENU_WIDTH = 100;
constexpr s32 MENU_HEIGHT = 60;

menu_anchor anchor_in_window() {
    menu_anchor anchor;
    anchor.window = menu_rect{0, 0, 400, 300};
    anchor.screen = menu_rect{0, 0, 1000, 1000};
    return anchor;
}

} // namespace

TEST_CASE("menu place: below a list item's text", "[menu_place]") {
    menu_anchor anchor = anchor_in_window();
    anchor.item = menu_rect{10, 250, 380, 44};
    anchor.text_x = 62;

    // past the window's bottom edge, which the menu may cover
    const menu_rect r = menu_place(anchor, MENU_WIDTH, MENU_HEIGHT);
    CHECK(r.x == 62);
    CHECK(r.y == 294);
    CHECK(r.width == MENU_WIDTH);
    CHECK(r.height == MENU_HEIGHT);
}

TEST_CASE("menu place: beside a grid cell, right when it fits inside the window", "[menu_place]") {
    menu_anchor anchor = anchor_in_window();
    anchor.grid = true;
    anchor.gap = 2;

    anchor.item = menu_rect{198, 40, 100, 90};
    menu_rect r = menu_place(anchor, MENU_WIDTH, MENU_HEIGHT);
    CHECK(r.x == 300);
    CHECK(r.y == 40);

    anchor.item.x = 199;
    r = menu_place(anchor, MENU_WIDTH, MENU_HEIGHT);
    CHECK(r.x == 97);
    CHECK(r.y == 40);
}

TEST_CASE("menu place: at the pointer, moved left to the screen's right edge", "[menu_place]") {
    menu_anchor anchor = anchor_in_window();
    anchor.grid = true;
    anchor.gap = 2;
    anchor.at_pointer = true;
    anchor.item = menu_rect{198, 40, 100, 90};
    anchor.pointer_x = 30;
    anchor.pointer_y = 20;

    // past the window's right edge, which the menu may cover
    menu_rect r = menu_place(anchor, MENU_WIDTH, MENU_HEIGHT);
    CHECK(r.x == 228);
    CHECK(r.y == 60);

    anchor.item.x = 890;
    r = menu_place(anchor, MENU_WIDTH, MENU_HEIGHT);
    CHECK(r.x == 900);
    CHECK(r.y == 60);

    // never left of the screen's left edge
    CHECK(menu_place(anchor, 2000, MENU_HEIGHT).x == 0);

    anchor.screen = menu_rect{};
    CHECK(menu_place(anchor, MENU_WIDTH, MENU_HEIGHT).x == 920);
}

TEST_CASE("menu place: below a list item's text, moved left to the screen's right edge", "[menu_place]") {
    menu_anchor anchor = anchor_in_window();
    anchor.screen = menu_rect{100, 0, 900, 1000};
    anchor.item = menu_rect{10, 250, 380, 44};
    anchor.text_x = 950;

    CHECK(menu_place(anchor, MENU_WIDTH, MENU_HEIGHT).x == 900);

    // no wider than the screen, never left of its left edge
    const menu_rect r = menu_place(anchor, 2000, MENU_HEIGHT);
    CHECK(r.x == 100);
    CHECK(r.width == 900);

    anchor.screen = menu_rect{};
    CHECK(menu_place(anchor, MENU_WIDTH, MENU_HEIGHT).x == 950);
}

TEST_CASE("menu place: moved up to the screen's bottom edge", "[menu_place]") {
    menu_anchor anchor = anchor_in_window();
    anchor.screen = menu_rect{0, 20, 1000, 300};
    anchor.item = menu_rect{10, 250, 380, 44};

    CHECK(menu_place(anchor, MENU_WIDTH, MENU_HEIGHT).y == 260);
    // never above the screen's top edge
    CHECK(menu_place(anchor, MENU_WIDTH, 400).y == 20);

    anchor.screen = menu_rect{};
    CHECK(menu_place(anchor, MENU_WIDTH, MENU_HEIGHT).y == 294);
}

TEST_CASE("label place: below the item, centered on a grid cell or on a list item's text", "[menu_place]") {
    menu_anchor anchor = anchor_in_window();
    anchor.item = menu_rect{10, 250, 380, 44};
    anchor.text_x = 62;
    menu_rect r = label_place(anchor, 2, MENU_WIDTH, MENU_HEIGHT);
    CHECK(r.x == 62);
    CHECK(r.y == 296);
    CHECK(r.width == MENU_WIDTH);
    CHECK(r.height == MENU_HEIGHT);

    anchor.grid = true;
    anchor.item = menu_rect{200, 40, 60, 90};
    r = label_place(anchor, 2, MENU_WIDTH, MENU_HEIGHT);
    CHECK(r.x == 180);
    CHECK(r.y == 132);
}

TEST_CASE("label place: above the item without room below on the screen", "[menu_place]") {
    menu_anchor anchor = anchor_in_window();
    anchor.screen = menu_rect{0, 0, 1000, 400};
    anchor.item = menu_rect{10, 300, 380, 44};
    anchor.text_x = 62;

    CHECK(label_place(anchor, 2, MENU_WIDTH, 54).y == 346);
    CHECK(label_place(anchor, 2, MENU_WIDTH, MENU_HEIGHT).y == 238);

    anchor.screen = menu_rect{};
    CHECK(label_place(anchor, 2, MENU_WIDTH, MENU_HEIGHT).y == 346);
}

TEST_CASE("label place: moved inward to the screen's left and right edges", "[menu_place]") {
    menu_anchor anchor = anchor_in_window();
    anchor.grid = true;
    anchor.screen = menu_rect{100, 0, 900, 1000};

    anchor.item = menu_rect{110, 40, 60, 90};
    CHECK(label_place(anchor, 2, MENU_WIDTH, MENU_HEIGHT).x == 100);
    anchor.item = menu_rect{930, 40, 60, 90};
    CHECK(label_place(anchor, 2, MENU_WIDTH, MENU_HEIGHT).x == 900);
    // the left edge wins for a label wider than the screen
    CHECK(label_place(anchor, 2, 2000, MENU_HEIGHT).x == 100);

    anchor.screen = menu_rect{};
    CHECK(label_place(anchor, 2, MENU_WIDTH, MENU_HEIGHT).x == 910);
}
