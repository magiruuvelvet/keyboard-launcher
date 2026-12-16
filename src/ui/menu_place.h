#pragma once

#include "core/types.h"

// where the frames of the action menu and the full-text label go, free of Qt. all rectangles share one coordinate space

struct menu_rect final {
    s32 x = 0;
    s32 y = 0;
    s32 width = 0;
    s32 height = 0;
};

struct menu_anchor final {
    bool grid = false;
    // opened by a right click: the pointer's offset to the item's top left corner applies
    // instead of the item's layout
    bool at_pointer = false;
    s32 pointer_x = 0;
    s32 pointer_y = 0;
    menu_rect item;   // the list row or the grid cell
    s32 text_x = 0;   // list only: left edge of the item's text
    s32 gap = 0;      // grid only: between the cell and the menu
    menu_rect window; // the frame, without the shadow margin
    menu_rect screen; // available area, empty when unknown
};

// below a list item's text, beside a grid cell, right if it fits inside the window and otherwise
// left, or with its top left corner at the pointer, then moved left to fit inside the screen's
// right edge and up to fit above its bottom edge, never past its left or top edge. no wider than
// the screen
menu_rect menu_place(const menu_anchor &anchor, s32 width, s32 height);

// the full-text label, gap away from the item: below a grid cell and centered on it, or below a
// list item with its left edge on the text. above the item when the screen's bottom edge leaves no
// room below, then moved inward to fit between the screen's left and right edges. at_pointer,
// pointer_x, pointer_y, gap and window of the anchor don't apply
menu_rect label_place(const menu_anchor &anchor, s32 gap, s32 width, s32 height);
