#include "ui/menu_place.h"

#include <algorithm>

menu_rect menu_place(const menu_anchor &anchor, s32 width, s32 height) {
    menu_rect out;
    out.width = width;
    out.height = height;

    const menu_rect &item = anchor.item;
    const menu_rect &screen = anchor.screen;
    if (anchor.at_pointer) {
        out.x = item.x + anchor.pointer_x;
        out.y = item.y + anchor.pointer_y;
        if (screen.width > 0 && out.x + width > screen.x + screen.width) {
            out.x = std::max(screen.x + screen.width - width, screen.x);
        }
    } else if (anchor.grid) {
        out.y = item.y;
        const s32 right = item.x + item.width + anchor.gap;
        const bool fits = right + width <= anchor.window.x + anchor.window.width;
        out.x = fits ? right : item.x - anchor.gap - width;
    } else {
        out.x = anchor.text_x;
        out.y = item.y + item.height;
    }

    if (screen.height > 0 && out.y + height > screen.y + screen.height) {
        out.y = std::max(screen.y + screen.height - height, screen.y);
    }
    return out;
}
