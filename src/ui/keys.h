#pragma once

#include "core/types.h"

// the keyboard model of the window, free of Qt: which command a key runs, and Alt taps

enum class key_name {
    other,    // text input and editing keys, which belong to the query input
    modifier, // Shift, Control, Meta and the like, Alt excluded
    alt,      // never AltGr
    up,
    down,
    left,
    right,
    page_up,
    page_down,
    enter,
    tab,
    escape,
    menu,
    u,
};

enum key_modifier : u32 {
    KEY_MOD_CTRL = 1u << 0,
    KEY_MOD_SHIFT = 1u << 1,
    KEY_MOD_ALT = 1u << 2,
    KEY_MOD_META = 1u << 3,
};

struct key_press final {
    key_name key = key_name::other;
    u32 modifiers = 0; // key_modifier bits held during the press
    bool repeat = false;
};

enum class key_command {
    pass, // the query input handles the key
    none, // consumed without effect
    hide,
    navigate_up,
    navigate_down,
    navigate_left, // falls back to pass unless the selection is in a grid of more than one item
    navigate_right,
    page_up,
    page_down,
    activate,
    complete,
    clear_query,
    toggle_menu,
    menu_up,
    menu_down,
    menu_run,
    submit_prompt,
    cancel_prompt,
};

// what the window shows, which decides the keys
enum class key_mode {
    query,
    menu, // the action menu is open
    prompt,
};

struct key_action final {
    bool close_menu = false; // before the command runs
    key_command command = key_command::pass;
};

// a pending Alt tap
struct key_state final {
    bool alt_pending = false;
};

key_action keys_press(key_state *s, const key_press &press, key_mode mode);

// toggle_menu for the release of an Alt tap, otherwise pass
key_command keys_release(key_state *s, key_name key);

// a pointer press or a focus change between Alt press and release
void keys_interrupt(key_state *s);
