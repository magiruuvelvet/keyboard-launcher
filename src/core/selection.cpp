#include "core/selection.h"

#include <algorithm>

namespace {

bool has_items(selection_sections sections, u32 instance) {
    return sections[instance] != nullptr && !sections[instance]->items.empty();
}

// first instance at or after from with items
bool next_with_items(selection_sections sections, u32 from, u32 *out) {
    for (u32 i = from; i < sections.size(); ++i) {
        if (has_items(sections, i)) {
            *out = i;
            return true;
        }
    }
    return false;
}

// last instance before before with items
bool previous_with_items(selection_sections sections, u32 before, u32 *out) {
    for (u32 i = std::min(before, static_cast<u32>(sections.size())); i > 0; --i) {
        if (has_items(sections, i - 1)) {
            *out = i - 1;
            return true;
        }
    }
    return false;
}

void place(selection *s, u32 instance, u32 item) {
    s->active = true;
    s->instance = instance;
    s->item = item;
}

void place_automatic(selection *s, selection_sections sections) {
    s->mode = selection_mode::automatic;
    s->key.clear();
    u32 instance = 0;
    if (next_with_items(sections, 0, &instance)) {
        place(s, instance, 0);
    } else {
        s->active = false;
    }
}

bool points_at_item(const selection &s, selection_sections sections) {
    return s.active &&
           s.instance < sections.size() &&
           sections[s.instance] != nullptr &&
           s.item < sections[s.instance]->items.size();
}

void track(selection *s, selection_sections sections) {
    s->mode = selection_mode::tracking;
    s->key = sections[s->instance]->items[s->item].key;
}

} // namespace

void selection_reset(selection *s) {
    *s = selection{};
}

void selection_update(selection *s, selection_sections sections) {
    if (s->mode == selection_mode::tracking &&
        s->active &&
        s->instance < sections.size() &&
        sections[s->instance] != nullptr) {
        const section &current = *sections[s->instance];
        const auto found = current.key_index.find(s->key);
        if (found != current.key_index.end() && found->second < current.items.size()) {
            s->item = found->second;
            return;
        }
    }
    place_automatic(s, sections);
}

bool selection_navigate(selection *s, selection_sections sections, selection_move move, u32 columns) {
    if (!points_at_item(*s, sections)) {
        return false;
    }

    const section &current = *sections[s->instance];
    const bool grid = current.layout == section_layout::grid;
    const u32 count = static_cast<u32>(current.items.size());
    // a single cell has nowhere to move sideways, the keys stay with the text cursor instead
    const bool sideways = grid && count > 1;
    if (!sideways && (move == selection_move::left || move == selection_move::right)) {
        return false;
    }

    // a list section moves like a grid of one column
    const u32 width = grid ? std::max(columns, 1u) : 1u;
    const u32 row = s->item / width;
    const u32 last_row = (count - 1) / width;
    u32 adjacent = 0;

    switch (move) {
        case selection_move::up:
            if (row > 0) {
                s->item -= width;
            } else if (previous_with_items(sections, s->instance, &adjacent)) {
                place(s, adjacent, static_cast<u32>(sections[adjacent]->items.size()) - 1);
            }
            break;
        case selection_move::down:
            if (row < last_row) {
                // a shorter last row ends at its last cell
                s->item = std::min(s->item + width, count - 1);
            } else if (next_with_items(sections, s->instance + 1, &adjacent)) {
                place(s, adjacent, 0);
            }
            break;
        case selection_move::left:
            if (s->item > 0) {
                --s->item;
            }
            break;
        case selection_move::right:
            if (s->item + 1 < count) {
                ++s->item;
            }
            break;
        case selection_move::page_up:
            if (previous_with_items(sections, s->instance, &adjacent)) {
                place(s, adjacent, 0);
            }
            break;
        case selection_move::page_down:
            if (next_with_items(sections, s->instance + 1, &adjacent)) {
                place(s, adjacent, 0);
            }
            break;
        default:
            return false;
    }

    track(s, sections);
    return true;
}

bool selection_select(selection *s, selection_sections sections, u32 instance, u32 item) {
    selection candidate;
    place(&candidate, instance, item);
    if (!points_at_item(candidate, sections)) {
        return false;
    }
    place(s, instance, item);
    track(s, sections);
    return true;
}

bool selection_same_position(const selection &a, const selection &b) {
    if (a.active != b.active) {
        return false;
    }
    return !a.active || (a.instance == b.instance && a.item == b.item);
}
