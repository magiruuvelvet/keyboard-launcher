#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

struct pass_attribute final {
    std::string_view name;
    std::string_view value;
};

// what a query shows of one Secret Service item
struct pass_entry final {
    std::string key; // the item's D-Bus object path
    std::string title;
    std::string username; // empty without one
};

struct pass_username_rules final {
    std::vector<std::string> attributes; // tried in order
    bool skip_label_name = false;        // a value equal to the label's last '/' component counts as absent
};

// the title is the Path attribute without its leading '/' when that is non-empty, otherwise the
// label. the username is the first attribute of rules present with a non-empty value
pass_entry pass_entry_make(
    std::string_view key, std::string_view label, std::span<const pass_attribute> attributes,
    const pass_username_rules &rules);

// bytewise by title, equal titles by key
void pass_entries_sort(std::vector<pass_entry> *entries);
