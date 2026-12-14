#include "plugins/desktop-entries/desktop_file.h"

#include "core/str.h"
#include "core/utf8.h"

#include <algorithm>
#include <cstddef>
#include <set>

namespace {

constexpr std::string_view ENTRY_GROUP = "Desktop Entry";
constexpr std::string_view ACTION_GROUP_PREFIX = "Desktop Action ";

constexpr bool blank(char c) {
    return c == ' ' || c == '\t';
}

constexpr bool key_char(char c) {
    return str_ascii_alpha(c) || str_ascii_digit(c) || c == '-';
}

constexpr bool locale_char(char c) {
    return c != '[' && c != ']' && c != '=' && !blank(c) && static_cast<unsigned char>(c) >= 0x20;
}

struct key_value final {
    std::string_view key;    // without the locale
    std::string_view locale; // empty for an unlocalized key
    std::string_view full;   // key and locale as written, which identifies a repeat
    std::string_view value;
};

// false for a line that is no key-value pair
bool split_key_value(std::string_view line, key_value *out) {
    std::size_t i = 0;
    while (i < line.size() && key_char(line[i])) {
        ++i;
    }

    if (i == 0) {
        return false;
    }

    out->key = line.substr(0, i);
    out->locale = {};

    if (i < line.size() && line[i] == '[') {
        const std::size_t start = ++i;
        while (i < line.size() && locale_char(line[i])) {
            ++i;
        }
        if (i == start || i >= line.size() || line[i] != ']') {
            return false;
        }
        out->locale = line.substr(start, i - start);
        ++i;
    }

    out->full = line.substr(0, i);

    while (i < line.size() && blank(line[i])) {
        ++i;
    }
    if (i >= line.size() || line[i] != '=') {
        return false;
    }
    ++i;
    while (i < line.size() && blank(line[i])) {
        ++i;
    }

    out->value = line.substr(i);
    return true;
}

// the group name of a header line, false for a line that is no header
bool group_header(std::string_view line, std::string_view *name) {
    if (line.size() < 3 || line.front() != '[' || line.back() != ']') {
        return false;
    }

    const std::string_view inner = line.substr(1, line.size() - 2);
    const auto valid = [](char c) {
        return c != '[' && c != ']' && static_cast<unsigned char>(c) >= 0x20;
    };

    if (!std::all_of(inner.begin(), inner.end(), valid)) {
        return false;
    }

    *name = inner;
    return true;
}

void assign_localized(desktop_localized *field, const key_value &kv, std::span<const std::string> locales) {
    if (kv.locale.empty()) {
        field->plain = kv.value;
        return;
    }

    // keys with an @modifier or an encoding never equal a listed locale
    const auto found = std::find(locales.begin(), locales.end(), kv.locale);
    if (found == locales.end()) {
        return;
    }

    const u32 rank = static_cast<u32>(found - locales.begin()) + 1;
    if (field->rank == 0 || rank < field->rank) {
        field->selected = kv.value;
        field->rank = rank;
    }
}

void assign(desktop_group *group, const key_value &kv, std::span<const std::string> locales) {
    if (kv.key == "Name") {
        assign_localized(&group->name, kv, locales);
        return;
    }
    if (kv.key == "GenericName") {
        assign_localized(&group->generic_name, kv, locales);
        return;
    }
    if (!kv.locale.empty()) {
        return;
    }

    std::string *field = nullptr;
    if (kv.key == "Type") {
        field = &group->type;
    } else if (kv.key == "Exec") {
        field = &group->exec;
    } else if (kv.key == "Icon") {
        field = &group->icon;
    } else if (kv.key == "Path") {
        field = &group->path;
    } else if (kv.key == "Hidden") {
        field = &group->hidden;
    } else if (kv.key == "Terminal") {
        field = &group->terminal;
    } else if (kv.key == "Actions") {
        field = &group->actions;
    }

    if (field != nullptr) {
        field->assign(kv.value);
    }
}

} // namespace

std::vector<std::string> desktop_locales(std::span<const std::string> languages) {
    std::vector<std::string> out;
    const auto add = [&out](std::string locale) {
        if (std::find(out.begin(), out.end(), locale) == out.end()) {
            out.push_back(std::move(locale));
        }
    };

    for (const std::string &tag : languages) {
        const std::size_t first = tag.find('-');
        const std::string language = tag.substr(0, first);
        if (language.empty()) {
            continue;
        }

        // the last subtag is the region when it has 2 letters or 3 digits, a script has 4 letters
        const std::size_t last = tag.rfind('-');
        if (first != std::string::npos) {
            const std::string_view region = std::string_view{tag}.substr(last + 1);
            if (region.size() == 2 || region.size() == 3) {
                add(language + "_" + std::string{region});
            }
        }

        add(language);
    }
    return out;
}

bool desktop_file_parse(
    std::string_view text, std::span<const std::string> locales, desktop_file *out, std::string *error) {
    *out = desktop_file{};
    if (!utf8_valid(text)) {
        *error = "not valid UTF-8";
        return false;
    }

    std::set<std::pair<std::string, std::string>> seen; // group and key as written
    std::string group_name;
    desktop_group *group = nullptr; // null outside the groups this plugin reads
    bool in_group = false;
    u32 line_number = 0;

    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) {
            end = text.size();
        }

        const std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        ++line_number;

        if (std::all_of(line.begin(), line.end(), blank) || line.front() == '#') {
            continue;
        }

        std::string_view header;
        if (group_header(line, &header)) {
            group_name = header;
            in_group = true;
            group = nullptr;
            if (header == ENTRY_GROUP) {
                out->has_entry = true;
                group = &out->entry;
            } else if (header.starts_with(ACTION_GROUP_PREFIX) && header.size() > ACTION_GROUP_PREFIX.size()) {
                const std::string_view id = header.substr(ACTION_GROUP_PREFIX.size());
                const auto same_id = [id](const std::pair<std::string, desktop_group> &action) {
                    return action.first == id;
                };
                auto found = std::find_if(out->actions.begin(), out->actions.end(), same_id);
                if (found == out->actions.end()) {
                    out->actions.emplace_back(std::string{id}, desktop_group{});
                    found = out->actions.end() - 1;
                }
                group = &found->second;
            }
            continue;
        }

        key_value kv;
        if (!split_key_value(line, &kv)) {
            *error = "line " + std::to_string(line_number) + " is neither a comment, a group header nor a key";
            return false;
        }
        if (!in_group) {
            continue;
        }
        if (!seen.emplace(group_name, std::string{kv.full}).second) {
            *error = "line " + std::to_string(line_number) + " repeats the key " + std::string{kv.full};
            return false;
        }
        if (group != nullptr) {
            assign(group, kv, locales);
        }
    }

    return true;
}

std::vector<std::string> desktop_action_ids(std::string_view actions) {
    std::vector<std::string> ids;
    std::size_t pos = 0;

    while (pos <= actions.size()) {
        std::size_t end = actions.find(';', pos);
        if (end == std::string_view::npos) {
            end = actions.size();
        }
        if (end > pos) {
            ids.emplace_back(actions.substr(pos, end - pos));
        }
        pos = end + 1;
    }

    return ids;
}
