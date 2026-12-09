#pragma once

#include "core/types.h"

// where the action menu's frame goes, free of Qt. all rectangles share one coordinate space

struct menu_rect final {
    s32 x = 0;
    s32 y = 0;
    s32 width = 0;
    s32 height = 0;
};

struct menu_anchor final {
    bool grid = false;
    menu_rect item;   // the list row or the grid cell
    s32 text_x = 0;   // list only: left edge of the item's text
    s32 gap = 0;      // grid only: between the cell and the menu
    menu_rect window; // the frame, without the shadow margin
    menu_rect screen; // available area, empty when unknown
};

// below a list item's text, or beside a grid cell: right if it fits inside the window, otherwise
// left. moved up to fit above the screen's bottom edge
menu_rect menu_place(const menu_anchor &anchor, s32 width, s32 height);
