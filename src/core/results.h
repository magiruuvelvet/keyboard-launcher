#pragma once

#include "core/plugin_abi.h"
#include "core/types.h"

#include <string>
#include <vector>

enum class action_kind {
    spawn,
    open,
    copy,
    set_query,
    invoke,
};

enum class section_layout {
    list,
    grid,
};

// args is the argv for spawn and exactly one non-empty payload for every other kind
struct result_action final {
    std::string label;
    action_kind kind = action_kind::spawn;
    bool sensitive = false; // copy only
    std::vector<std::string> args;
    std::string cwd; // spawn only
};

struct result_item final {
    std::string key;
    std::string title;
    std::string subtitle;
    std::string image;
    std::string completion;
    std::vector<result_action> actions;
};

// both copy plugin memory only after checking each length and count against the KBL_MAX_*
// limits, and validate UTF-8 on the copy. false with error naming the violation; out is then
// unspecified
bool results_copy_action(const kbl_action &action, result_action *out, std::string *error);
bool results_copy_item(const kbl_item &item, result_item *out, std::string *error);

// false for a value outside the KBL_LAYOUT_* constants
bool results_layout(u32 value, section_layout *out);
