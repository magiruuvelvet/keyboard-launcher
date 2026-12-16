#include "ui/menu_place.h"

#include <algorithm>

menu_rect menu_place(const menu_anchor &anchor, s32 width, s32 height) {
    const menu_rect &item = anchor.item;
    const menu_rect &screen = anchor.screen;
    if (screen.width > 0) {
        width = std::min(width, screen.width);
    }

    menu_rect out;
    out.width = width;
    out.height = height;
    if (anchor.at_pointer) {
        out.x = item.x + anchor.pointer_x;
        out.y = item.y + anchor.pointer_y;
    } else if (anchor.grid) {
        out.y = item.y;
        const s32 right = item.x + item.width + anchor.gap;
        const bool fits = right + width <= anchor.window.x + anchor.window.width;
        out.x = fits ? right : item.x - anchor.gap - width;
    } else {
        out.x = anchor.text_x;
        out.y = item.y + item.height;
    }

    if (screen.width > 0 && out.x + width > screen.x + screen.width) {
        out.x = std::max(screen.x + screen.width - width, screen.x);
    }
    if (screen.height > 0 && out.y + height > screen.y + screen.height) {
        out.y = std::max(screen.y + screen.height - height, screen.y);
    }
    return out;
}

menu_rect label_place(const menu_anchor &anchor, s32 gap, s32 width, s32 height) {
    menu_rect out;
    out.width = width;
    out.height = height;

    const menu_rect &item = anchor.item;
    const menu_rect &screen = anchor.screen;
    out.x = anchor.grid ? item.x + (item.width - width) / 2 : anchor.text_x;
    out.y = item.y + item.height + gap;

    if (screen.height > 0 && out.y + height > screen.y + screen.height) {
        out.y = item.y - gap - height;
    }
    if (screen.width > 0) {
        // the left edge wins over the right one for a label wider than the screen
        out.x = std::max(std::min(out.x, screen.x + screen.width - width), screen.x);
    }
    return out;
}
