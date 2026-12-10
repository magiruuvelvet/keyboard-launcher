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

key_command command(key_name key, u32 modifiers = 0) {
    key_state s;
    const key_action action = keys_press(&s, press_of(key, modifiers), false);
    CHECK_FALSE(action.close_menu);
    return action.command;
}

bool same(const key_action &a, bool close_menu, key_command c) {
    return a.close_menu == close_menu && a.command == c;
}

} // namespace

TEST_CASE("keys: an Alt tap is a press and release with no other key press between", "[keys]") {
    key_state s;
    keys_press(&s, press_of(key_name::alt), false);
    // auto-repeat while held doesn't count as another press
    keys_press(&s, press_of(key_name::alt, KEY_MOD_ALT, true), false);
    CHECK(keys_release(&s, key_name::alt) == key_command::toggle_menu);
    CHECK(keys_release(&s, key_name::alt) == key_command::pass);

    // Alt as a modifier
    keys_press(&s, press_of(key_name::alt), false);
    keys_press(&s, press_of(key_name::other, KEY_MOD_ALT), false);
    CHECK(keys_release(&s, key_name::alt) == key_command::pass);

    keys_press(&s, press_of(key_name::alt, KEY_MOD_CTRL), false);
    CHECK(keys_release(&s, key_name::alt) == key_command::pass);

    keys_press(&s, press_of(key_name::alt), false);
    keys_press(&s, press_of(key_name::modifier, KEY_MOD_ALT), false);
    CHECK(keys_release(&s, key_name::alt) == key_command::pass);

    // a pointer press or a focus change
    keys_press(&s, press_of(key_name::alt), false);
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
    CHECK(same(keys_press(&s, press_of(key_name::up), true), false, key_command::menu_up));
    CHECK(same(keys_press(&s, press_of(key_name::down), true), false, key_command::menu_down));
    CHECK(same(keys_press(&s, press_of(key_name::enter), true), false, key_command::menu_run));
    CHECK(same(keys_press(&s, press_of(key_name::escape), true), true, key_command::none));
    CHECK(same(keys_press(&s, press_of(key_name::menu), true), false, key_command::toggle_menu));
    CHECK(same(keys_press(&s, press_of(key_name::u, KEY_MOD_CTRL), true), true, key_command::clear_query));
    CHECK(same(keys_press(&s, press_of(key_name::other), true), true, key_command::pass));
    CHECK(same(keys_press(&s, press_of(key_name::page_up), true), true, key_command::page_up));

    // a modifier held for the next key, or the start of the closing Alt tap
    CHECK(same(keys_press(&s, press_of(key_name::modifier), true), false, key_command::pass));
    CHECK(same(keys_press(&s, press_of(key_name::alt), true), false, key_command::pass));
    CHECK(keys_release(&s, key_name::alt) == key_command::toggle_menu);
}
