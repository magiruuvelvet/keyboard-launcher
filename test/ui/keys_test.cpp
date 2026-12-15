#include "ui/keys.h"

#include <catch2/catch_test_macros.hpp>

namespace {

key_press press_of(key_name key, u32 modifiers = 0, bool repeat = false) {
    key_press press;
    press.key = key;
    press.modifiers = modifiers;
    press.repeat = repeat;
    return press;
}

key_command command(key_name key, u32 modifiers = 0, key_mode mode = key_mode::query) {
    key_state s;
    const key_action action = keys_press(&s, press_of(key, modifiers), mode);
    CHECK_FALSE(action.close_menu);
    return action.command;
}

bool same(const key_action &a, bool close_menu, key_command c) {
    return a.close_menu == close_menu && a.command == c;
}

} // namespace

TEST_CASE("keys: an Alt tap is a press and release with no other key press between", "[keys]") {
    key_state s;
    keys_press(&s, press_of(key_name::alt), key_mode::query);
    // auto-repeat while held doesn't count as another press
    keys_press(&s, press_of(key_name::alt, KEY_MOD_ALT, true), key_mode::query);
    CHECK(keys_release(&s, key_name::alt) == key_command::toggle_menu);
    CHECK(keys_release(&s, key_name::alt) == key_command::pass);

    // Alt as a modifier
    keys_press(&s, press_of(key_name::alt), key_mode::query);
    keys_press(&s, press_of(key_name::other, KEY_MOD_ALT), key_mode::query);
    CHECK(keys_release(&s, key_name::alt) == key_command::pass);

    keys_press(&s, press_of(key_name::alt, KEY_MOD_CTRL), key_mode::query);
    CHECK(keys_release(&s, key_name::alt) == key_command::pass);

    keys_press(&s, press_of(key_name::alt), key_mode::query);
    keys_press(&s, press_of(key_name::modifier, KEY_MOD_ALT), key_mode::query);
    CHECK(keys_release(&s, key_name::alt) == key_command::pass);

    // a pointer press or a focus change
    keys_press(&s, press_of(key_name::alt), key_mode::query);
    keys_interrupt(&s);
    CHECK(keys_release(&s, key_name::alt) == key_command::pass);
}

TEST_CASE("keys: commands without the action menu", "[keys]") {
    CHECK(command(key_name::escape) == key_command::hide);
    CHECK(command(key_name::enter) == key_command::activate);
    CHECK(command(key_name::tab) == key_command::complete);
    CHECK(command(key_name::menu) == key_command::toggle_menu);
    CHECK(command(key_name::up) == key_command::navigate_up);
    CHECK(command(key_name::left) == key_command::navigate_left);
    CHECK(command(key_name::page_down) == key_command::page_down);
    CHECK(command(key_name::u, KEY_MOD_CTRL) == key_command::clear_query);
    CHECK(command(key_name::u, KEY_MOD_CTRL | KEY_MOD_SHIFT) == key_command::clear_query);
    CHECK(command(key_name::u) == key_command::pass);
    CHECK(command(key_name::u, KEY_MOD_CTRL | KEY_MOD_ALT) == key_command::pass);
    CHECK(command(key_name::other) == key_command::pass);
}

TEST_CASE("keys: the action menu takes Up, Down, Enter, Esc and Menu, other keys close it first", "[keys]") {
    key_state s;
    CHECK(same(keys_press(&s, press_of(key_name::up), key_mode::menu), false, key_command::menu_up));
    CHECK(same(keys_press(&s, press_of(key_name::down), key_mode::menu), false, key_command::menu_down));
    CHECK(same(keys_press(&s, press_of(key_name::enter), key_mode::menu), false, key_command::menu_run));
    CHECK(same(keys_press(&s, press_of(key_name::escape), key_mode::menu), true, key_command::none));
    CHECK(same(keys_press(&s, press_of(key_name::menu), key_mode::menu), false, key_command::toggle_menu));
    CHECK(same(keys_press(&s, press_of(key_name::u, KEY_MOD_CTRL), key_mode::menu), true, key_command::clear_query));
    CHECK(same(keys_press(&s, press_of(key_name::other), key_mode::menu), true, key_command::pass));
    CHECK(same(keys_press(&s, press_of(key_name::page_up), key_mode::menu), true, key_command::page_up));

    // a modifier held for the next key, or the start of the closing Alt tap
    CHECK(same(keys_press(&s, press_of(key_name::modifier), key_mode::menu), false, key_command::pass));
    CHECK(same(keys_press(&s, press_of(key_name::alt), key_mode::menu), false, key_command::pass));
    CHECK(keys_release(&s, key_name::alt) == key_command::toggle_menu);
}

TEST_CASE("keys: prompt mode submits, cancels and edits, navigation does nothing", "[keys]") {
    CHECK(command(key_name::enter, 0, key_mode::prompt) == key_command::submit_prompt);
    CHECK(command(key_name::escape, 0, key_mode::prompt) == key_command::cancel_prompt);
    CHECK(command(key_name::u, KEY_MOD_CTRL, key_mode::prompt) == key_command::clear_query);
    CHECK(command(key_name::other, 0, key_mode::prompt) == key_command::pass);
    CHECK(command(key_name::left, 0, key_mode::prompt) == key_command::pass);
    CHECK(command(key_name::up, 0, key_mode::prompt) == key_command::none);
    CHECK(command(key_name::page_down, 0, key_mode::prompt) == key_command::none);
    CHECK(command(key_name::tab, 0, key_mode::prompt) == key_command::none);
    CHECK(command(key_name::menu, 0, key_mode::prompt) == key_command::none);

    key_state s;
    keys_press(&s, press_of(key_name::alt), key_mode::prompt);
    CHECK(keys_release(&s, key_name::alt) == key_command::pass);
}
