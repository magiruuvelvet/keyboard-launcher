#include "ui/menu_place.h"

#include <algorithm>

menu_rect menu_place(const menu_anchor &anchor, s32 width, s32 height) {
    menu_rect out;
    out.width = width;
    out.height = height;

    const menu_rect &item = anchor.item;
    if (anchor.grid) {
        out.y = item.y;
        const s32 right = item.x + item.width + anchor.gap;
        const bool fits = right + width <= anchor.window.x + anchor.window.width;
        out.x = fits ? right : item.x - anchor.gap - width;
    } else {
        out.x = anchor.text_x;
        out.y = item.y + item.height;
    }

    const menu_rect &screen = anchor.screen;
    if (screen.height > 0 && out.y + height > screen.y + screen.height) {
        out.y = std::max(screen.y + screen.height - height, screen.y);
    }
    return out;
}
