#include "plugins/pass/pass_entry.h"
#include "test_plugin.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>
#include <vector>

namespace {

using settings_list = std::vector<std::pair<std::string, std::string>>;

bool refused(settings_list settings, std::vector<std::string> empty_lists = {}) {
    test_recorder rec;
    rec.plugin = "pass";
    rec.settings = std::move(settings);
    rec.empty_lists = std::move(empty_lists);
    return test_plugin_create_fails(&rec);
}

const pass_username_rules DEFAULT_USERNAMES{{"UserName", "username", "user"}, false};

} // namespace

// create never contacts the service, which keeps these independent of the session bus
TEST_CASE("pass: create refuses invalid settings", "[plugins][pass]") {
    CHECK(refused({}));
    CHECK(refused({{"collection", ""}}));
    CHECK(refused({{"collection", "Login"}}, {"username_attributes"}));
    CHECK(refused({{"collection", "Login"}, {"username_attributes", "login"}, {"username_attributes", ""}}));
    CHECK(refused({{"collection", "Login"}, {"icon", ""}}));
    CHECK(refused({{"collection", "Login"}, {"username_skip_label_name", "yes"}}));

    CHECK_FALSE(refused({{"collection", "Login"}}));
    CHECK_FALSE(
        refused({{"collection", "/org/freedesktop/secrets/collection/login"}, {"username_attributes", "login"}}));
}

TEST_CASE("pass: the title is the Path attribute without its slash, otherwise the label", "[plugins][pass]") {
    const pass_attribute with_path[] = {{"Path", "/nas/samba"}, {"UserName", "me"}};
    CHECK(pass_entry_make("/c/1", "samba", with_path, DEFAULT_USERNAMES).title == "nas/samba");

    const pass_attribute empty_path[] = {{"Path", ""}};
    CHECK(pass_entry_make("/c/1", "Folder/samba", empty_path, DEFAULT_USERNAMES).title == "Folder/samba");
    CHECK(pass_entry_make("/c/1", "samba", {}, DEFAULT_USERNAMES).title == "samba");
}

TEST_CASE("pass: the username is the first listed attribute with a non-empty value", "[plugins][pass]") {
    const pass_attribute attributes[] = {{"user", "third"}, {"UserName", ""}, {"username", "second"}};
    CHECK(pass_entry_make("/c/1", "x", attributes, DEFAULT_USERNAMES).username == "second");

    const pass_username_rules only_login{{"login"}, false};
    CHECK(pass_entry_make("/c/1", "x", attributes, only_login).username.empty());
}

TEST_CASE("pass: username_skip_label_name passes over a value equal to the label's last component", "[plugins][pass]") {
    const pass_username_rules skip{{"UserName", "username", "user"}, true};

    const pass_attribute echoed[] = {{"UserName", "samba"}, {"user", "me"}};
    CHECK(pass_entry_make("/c/1", "nas/samba", echoed, skip).username == "me");
    CHECK(pass_entry_make("/c/1", "nas/samba", echoed, DEFAULT_USERNAMES).username == "samba");

    const pass_attribute only_echo[] = {{"UserName", "samba"}};
    CHECK(pass_entry_make("/c/1", "samba", only_echo, skip).username.empty());
    CHECK(pass_entry_make("/c/1", "nas/Samba", only_echo, skip).username == "samba");
    CHECK(pass_entry_make("/c/1", "nas/samba/", only_echo, skip).username == "samba");
}

TEST_CASE("pass: entries order bytewise by title", "[plugins][pass]") {
    std::vector<pass_entry> entries{
        {"/c/1", "b", ""},
        {"/c/2", "B", ""},
        {"/c/3", "\xC3\xA4", ""},
        {"/c/4", "a", ""},
    };
    pass_entries_sort(&entries);
    std::vector<std::string> titles;
    for (const pass_entry &entry : entries) {
        titles.push_back(entry.title);
    }
    CHECK(titles == std::vector<std::string>{"B", "a", "b", "\xC3\xA4"});
}
