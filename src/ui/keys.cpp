#include "ui/keys.h"

namespace {

constexpr u32 TAP_BLOCKERS = KEY_MOD_CTRL | KEY_MOD_SHIFT | KEY_MOD_META;

// Ctrl+U, Shift aside
key_command u_command(const key_press &press) {
    const u32 held = press.modifiers & (KEY_MOD_CTRL | KEY_MOD_ALT | KEY_MOD_META);
    return held == KEY_MOD_CTRL ? key_command::clear_query : key_command::pass;
}

// editing keys and Ctrl+U work on the input, navigation keys and Tab do nothing
key_command prompt_command(const key_press &press) {
    switch (press.key) {
        case key_name::enter:
            return key_command::submit_prompt;
        case key_name::escape:
            return key_command::cancel_prompt;
        case key_name::up:
        case key_name::down:
        case key_name::page_up:
        case key_name::page_down:
        case key_name::tab:
        case key_name::menu:
            return key_command::none;
        case key_name::u:
            return u_command(press);
        case key_name::left:
        case key_name::right:
        case key_name::other:
        case key_name::modifier:
        case key_name::alt:
        default:
            return key_command::pass;
    }
}

key_command menu_closed_command(const key_press &press) {
    switch (press.key) {
        case key_name::escape:
            return key_command::hide;
        case key_name::up:
            return key_command::navigate_up;
        case key_name::down:
            return key_command::navigate_down;
        case key_name::left:
            return key_command::navigate_left;
        case key_name::right:
            return key_command::navigate_right;
        case key_name::page_up:
            return key_command::page_up;
        case key_name::page_down:
            return key_command::page_down;
        case key_name::enter:
            return key_command::activate;
        case key_name::tab:
            return key_command::complete;
        case key_name::menu:
            return key_command::toggle_menu;
        case key_name::u:
            return u_command(press);
        case key_name::other:
        case key_name::modifier:
        case key_name::alt:
        default:
            return key_command::pass;
    }
}

} // namespace

key_action keys_press(key_state *s, const key_press &press, key_mode mode) {
    if (press.key == key_name::alt) {
        // an Alt tap does nothing in prompt mode
        if (!press.repeat) {
            s->alt_pending = mode != key_mode::prompt && (press.modifiers & TAP_BLOCKERS) == 0;
        }
        return key_action{false, key_command::pass};
    }
    s->alt_pending = false;

    if (press.key == key_name::modifier) {
        return key_action{false, key_command::pass};
    }
    if (mode == key_mode::prompt) {
        return key_action{false, prompt_command(press)};
    }
    if (mode != key_mode::menu) {
        return key_action{false, menu_closed_command(press)};
    }
    switch (press.key) {
        case key_name::up:
            return key_action{false, key_command::menu_up};
        case key_name::down:
            return key_action{false, key_command::menu_down};
        case key_name::enter:
            return key_action{false, key_command::menu_run};
        case key_name::escape:
            return key_action{true, key_command::none};
        case key_name::menu:
            return key_action{false, key_command::toggle_menu};
        default:
            return key_action{true, menu_closed_command(press)};
    }
}

key_command keys_release(key_state *s, key_name key) {
    if (key != key_name::alt || !s->alt_pending) {
        return key_command::pass;
    }
    s->alt_pending = false;
    return key_command::toggle_menu;
}

void keys_interrupt(key_state *s) {
    s->alt_pending = false;
}
