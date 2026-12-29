#pragma once

#include "core/types.h"

#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct desktop_localized final {
    std::string plain;
    std::string selected;
    u32 rank = 0;

    const std::string &value() const {
        return this->selected.empty() ? this->plain : this->selected;
    }
};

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
    std::vector<std::pair<std::string, desktop_group>> actions;
};

std::vector<std::string> desktop_locales(std::span<const std::string> languages);

bool desktop_file_parse(
    std::string_view text, std::span<const std::string> locales, desktop_file *out, std::string *error);

std::vector<std::string> desktop_action_ids(std::string_view actions);
