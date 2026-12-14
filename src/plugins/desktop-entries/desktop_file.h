#pragma once

#include "core/types.h"

#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// a localized key resolved while parsing. all values are raw, with their string escapes
struct desktop_localized final {
    std::string plain;    // the unlocalized key
    std::string selected; // the localized key the lookup chose, empty for none
    u32 rank = 0;         // 1 + index of selected's locale, 0 for none

    // the selected value, or the unlocalized one
    const std::string &value() const {
        return this->selected.empty() ? this->plain : this->selected;
    }
};

// the keys of one group this plugin reads, raw. an empty value counts as missing
struct desktop_group final {
    desktop_localized name;
    desktop_localized generic_name;
    std::string type;
    std::string exec;
    std::string icon;
    std::string path;
    std::string hidden;
    std::string terminal;
    std::string actions;
};

struct desktop_file final {
    bool has_entry = false;
    desktop_group entry;
    std::vector<std::pair<std::string, desktop_group>> actions; // by action id, in file order
};

// the locale suffixes to try for a list of canonical language tags, most preferred first:
// ll_CC then ll for a tag with a region, only ll otherwise, without duplicates
std::vector<std::string> desktop_locales(std::span<const std::string> languages);

// one pass over a file's text. false with the reason for text that is no valid entry file
bool desktop_file_parse(
    std::string_view text, std::span<const std::string> locales, desktop_file *out, std::string *error);

// an unescaped Actions value split into its identifiers, without empty ones
std::vector<std::string> desktop_action_ids(std::string_view actions);
