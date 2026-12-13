#pragma once

#include "core/results.h"
#include "core/types.h"

#include <span>
#include <string>

enum class selection_mode {
    // the first item of the first section with items
    automatic,
    // the (instance, key) identity, whatever its position
    tracking,
};

enum class selection_move {
    up,
    down,
    left,
    right,
    page_up,
    page_down,
};

struct selection final {
    selection_mode mode = selection_mode::automatic;
    bool active = false; // instance and item are meaningful
    u32 instance = 0;
    u32 item = 0;
    std::string key; // tracking mode only
};

// sections in instance order. diagnostics are never selected
using selection_sections = std::span<const section *const>;

// automatic mode without an item, for a new generation
void selection_reset(selection *s);

// follows section changes: a tracked item keeps its identity, or once it is gone the selection
// falls back to automatic mode
void selection_update(selection *s, selection_sections sections);

// moves within sections, with columns cells per grid row, and switches to tracking mode. false
// when the move doesn't apply: nothing is selected, or left and right outside a grid section with
// more than one item, which belong to the text cursor
bool selection_navigate(selection *s, selection_sections sections, selection_move move, u32 columns);

// selects an item explicitly and switches to tracking mode. false for an item that doesn't exist
bool selection_select(selection *s, selection_sections sections, u32 instance, u32 item);

// same active state and position
bool selection_same_position(const selection &a, const selection &b);
