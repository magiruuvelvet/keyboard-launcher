#pragma once

#include "core/types.h"
#include "plugin_abi.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

enum class action_kind {
    spawn,
    open,
    copy,
    set_query,
    invoke,
    prompt,
};

enum class section_layout {
    list,
    grid,
};

// args is the argv for spawn, the action id and the prompt text for prompt, and exactly one
// non-empty payload for every other kind
struct result_action final {
    std::string label;
    action_kind kind = action_kind::spawn;
    bool sensitive = false; // copy only
    std::vector<std::string> args;
    std::string cwd; // spawn only
};

enum class image_kind {
    none, // the fallback
    file,
    icon,
    text,
};

// ref is empty exactly when kind is none
struct item_image final {
    image_kind kind = image_kind::none;
    std::string ref;

    bool operator==(const item_image &) const = default;
};

struct result_item final {
    std::string key;
    std::string title;
    std::string subtitle;
    item_image image;
    std::string completion;
    std::vector<result_action> actions;
    bool highlight = false;
};

struct image_update final {
    std::string key;
    item_image image;
};

// one generation's updates drained from an instance. images only refer to keys pushed in that
// generation and apply after items
struct section_updates final {
    u64 generation = 0;
    std::optional<section_layout> layout;
    std::vector<result_item> items;
    std::vector<image_update> images;
    std::vector<std::string> diagnostics;
};

// an instance's results for one generation, 0 meaning none. diagnostics render before items
struct section final {
    u64 generation = 0;
    section_layout layout = section_layout::list;
    std::vector<std::string> diagnostics;
    std::vector<result_item> items;
    std::unordered_map<std::string, u32> key_index;
};

// what one results_apply call changed. new diagnostics and items are appended
struct section_change final {
    bool layout = false;
    u32 first_new_diagnostic = 0;
    u32 first_new_item = 0;
    std::vector<u32> images; // ascending indices of items that existed before and got a new image
};

// both copy plugin memory only after checking each length and count against the KBL_MAX_*
// limits, and validate UTF-8 on the copy. false with error describing the violation. out is then
// unspecified
bool results_copy_action(const kbl_action &action, result_action *out, std::string *error);
bool results_copy_item(const kbl_item &item, result_item *out, std::string *error);
// the ABI's name of a kind, such as "set_query"
const char *results_kind_name(action_kind kind);

// kind is one of KBL_IMAGE_*, ignored for an empty ref
bool results_copy_image(u32 kind, kbl_str ref, item_image *out, std::string *error);

// false for a value outside the KBL_LAYOUT_* constants
bool results_layout(u32 value, section_layout *out);

// a section without diagnostics and items renders nothing
bool results_section_empty(const section &s);

// clears s for generation, with the default layout
void results_reset(section *s, u64 generation);

// applies updates of the section's generation, moving out of them. false without a visible
// change, which includes updates of another generation
bool results_apply(section *s, section_updates *updates, section_change *change);
