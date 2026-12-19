#include "core/results.h"

#include "core/paths.h"
#include "core/str.h"

#include <fmt/format.h>

#include <algorithm>
#include <concepts>
#include <string>
#include <string_view>

namespace {

// field is formatted only on failure, which keeps the common path free of formatting
template<std::invocable Field>
bool copy_string(kbl_str value, std::string *out, std::string *error, Field field) {
    const str_status status = str_copy(value, out);
    if (status != str_status::ok) {
        *error = str_status_message(field(), value, status);
        return false;
    }
    return true;
}

bool copy_optional(
    kbl_str value, std::string_view prefix, std::string_view name, std::string *out, std::string *error) {
    return copy_string(value, out, error, [prefix, name] {
        return fmt::format("{}{}", prefix, name);
    });
}

bool copy_required(
    kbl_str value, std::string_view prefix, std::string_view name, std::string *out, std::string *error) {
    if (value.len == 0) {
        *error = fmt::format("{}{} is missing", prefix, name);
        return false;
    }
    return copy_optional(value, prefix, name, out, error);
}

bool kind_from(u32 value, action_kind *out) {
    switch (value) {
        case KBL_ACTION_SPAWN:
            *out = action_kind::spawn;
            return true;
        case KBL_ACTION_OPEN:
            *out = action_kind::open;
            return true;
        case KBL_ACTION_COPY:
            *out = action_kind::copy;
            return true;
        case KBL_ACTION_SET_QUERY:
            *out = action_kind::set_query;
            return true;
        case KBL_ACTION_INVOKE:
            *out = action_kind::invoke;
            return true;
        case KBL_ACTION_PROMPT:
            *out = action_kind::prompt;
            return true;
        default:
            return false;
    }
}

} // namespace

const char *results_kind_name(action_kind kind) {
    switch (kind) {
        case action_kind::spawn:
            return "spawn";
        case action_kind::open:
            return "open";
        case action_kind::copy:
            return "copy";
        case action_kind::set_query:
            return "set_query";
        case action_kind::invoke:
            return "invoke";
        case action_kind::prompt:
            return "prompt";
        default:
            return "unknown";
    }
}

namespace {

// prefix identifies the action in messages, such as "actions[2]."
bool copy_action(const kbl_action &action, std::string_view prefix, result_action *out, std::string *error) {
    if (!kind_from(action.kind, &out->kind)) {
        *error = fmt::format("{}kind {} is unknown", prefix, action.kind);
        return false;
    }

    const char *kind = results_kind_name(out->kind);
    if (out->kind == action_kind::spawn) {
        if (action.arg_count == 0) {
            *error = fmt::format("{}args is empty, spawn needs an argv", prefix);
            return false;
        }
        if (action.arg_count > KBL_MAX_ARGS) {
            *error = fmt::format("{}args has {} entries, the limit is {}", prefix, action.arg_count, +KBL_MAX_ARGS);
            return false;
        }
    } else {
        const u32 payloads = out->kind == action_kind::prompt ? 2 : 1;
        if (action.arg_count != payloads) {
            *error =
                fmt::format("{}args has {} entries, {} needs exactly {}", prefix, action.arg_count, kind, payloads);
            return false;
        }
    }

    if (action.args == nullptr) {
        *error = fmt::format("{}args is null with count {}", prefix, action.arg_count);
        return false;
    }

    // the program for spawn, every payload of every other kind
    const u32 required = out->kind == action_kind::spawn ? 1 : action.arg_count;
    for (u32 i = 0; i < required; ++i) {
        if (action.args[i].len == 0) {
            *error = fmt::format("{}args[{}] is empty, {} needs it", prefix, i, kind);
            return false;
        }
    }

    if (!copy_required(action.label, prefix, "label", &out->label, error)) {
        return false;
    }

    out->args.resize(action.arg_count);
    for (u32 i = 0; i < action.arg_count; ++i) {
        const auto field = [prefix, i] {
            return fmt::format("{}args[{}]", prefix, i);
        };
        if (!copy_string(action.args[i], &out->args[i], error, field)) {
            return false;
        }
    }

    out->cwd.clear();
    if (out->kind == action_kind::spawn && !copy_optional(action.cwd, prefix, "cwd", &out->cwd, error)) {
        return false;
    }

    out->sensitive = out->kind == action_kind::copy && (action.flags & KBL_ACTION_SENSITIVE) != 0;
    return true;
}

bool image_kind_from(u32 value, image_kind *out) {
    switch (value) {
        case KBL_IMAGE_FILE:
            *out = image_kind::file;
            return true;
        case KBL_IMAGE_ICON:
            *out = image_kind::icon;
            return true;
        case KBL_IMAGE_TEXT:
            *out = image_kind::text;
            return true;
        default:
            return false;
    }
}

} // namespace

bool results_copy_image(u32 kind, kbl_str ref, item_image *out, std::string *error) {
    if (!copy_optional(ref, "", "image", &out->ref, error)) {
        return false;
    }
    if (out->ref.empty()) {
        out->kind = image_kind::none;
        return true;
    }

    if (!image_kind_from(kind, &out->kind)) {
        *error = fmt::format("image kind {} is unknown", kind);
        return false;
    }
    if (out->kind == image_kind::file && !paths_is_absolute(out->ref)) {
        *error = "image is a relative path, a file image needs an absolute one";
        return false;
    }
    if (out->kind == image_kind::text && out->ref.size() > KBL_MAX_TEXT_IMAGE_LEN) {
        *error = fmt::format(
            "image is {} bytes long, the limit for a text image is {}", out->ref.size(), +KBL_MAX_TEXT_IMAGE_LEN);
        return false;
    }
    return true;
}

bool results_copy_action(const kbl_action &action, result_action *out, std::string *error) {
    return copy_action(action, "", out, error);
}

bool results_copy_item(const kbl_item &item, result_item *out, std::string *error) {
    if (!copy_required(item.key, "", "key", &out->key, error) ||
        !copy_required(item.title, "", "title", &out->title, error) ||
        !copy_optional(item.subtitle, "", "subtitle", &out->subtitle, error) ||
        !results_copy_image(item.image_kind, item.image, &out->image, error) ||
        !copy_optional(item.completion, "", "completion", &out->completion, error)) {
        return false;
    }

    out->highlight = (item.flags & KBL_ITEM_HIGHLIGHT) != 0;

    if (item.action_count > KBL_MAX_ACTIONS) {
        *error = fmt::format("actions has {} entries, the limit is {}", item.action_count, +KBL_MAX_ACTIONS);
        return false;
    }
    if (item.action_count != 0 && item.actions == nullptr) {
        *error = fmt::format("actions is null with count {}", item.action_count);
        return false;
    }

    out->actions.resize(item.action_count);

    for (u32 i = 0; i < item.action_count; ++i) {
        if (!copy_action(item.actions[i], fmt::format("actions[{}].", i), &out->actions[i], error)) {
            return false;
        }
    }

    return true;
}

bool results_section_empty(const section &s) {
    return s.diagnostics.empty() && s.items.empty();
}

void results_reset(section *s, u64 generation) {
    s->generation = generation;
    s->layout = section_layout::list;
    s->diagnostics.clear();
    s->items.clear();
    s->key_index.clear();
}

bool results_apply(section *s, section_updates *updates, section_change *change) {
    *change = section_change{};
    if (s->generation == 0 || updates->generation != s->generation) {
        return false;
    }

    change->layout = updates->layout.has_value() && *updates->layout != s->layout;
    if (updates->layout.has_value()) {
        s->layout = *updates->layout;
    }

    change->first_new_diagnostic = static_cast<u32>(s->diagnostics.size());
    for (std::string &diagnostic : updates->diagnostics) {
        s->diagnostics.push_back(std::move(diagnostic));
    }

    // staging already enforced the cap and unique keys within the generation
    change->first_new_item = static_cast<u32>(s->items.size());
    for (result_item &item : updates->items) {
        s->key_index.emplace(item.key, static_cast<u32>(s->items.size()));
        s->items.push_back(std::move(item));
    }

    bool images = false;
    for (image_update &update : updates->images) {
        const auto found = s->key_index.find(update.key);
        if (found == s->key_index.end()) {
            continue;
        }
        const u32 index = found->second;
        if (s->items[index].image == update.image) {
            continue;
        }
        s->items[index].image = std::move(update.image);
        images = true;
        if (index < change->first_new_item) {
            change->images.push_back(index);
        }
    }

    std::sort(change->images.begin(), change->images.end());
    change->images.erase(std::unique(change->images.begin(), change->images.end()), change->images.end());

    return change->layout ||
           change->first_new_diagnostic != s->diagnostics.size() ||
           change->first_new_item != s->items.size() ||
           images;
}

bool results_layout(u32 value, section_layout *out) {
    switch (value) {
        case KBL_LAYOUT_LIST:
            *out = section_layout::list;
            return true;
        case KBL_LAYOUT_GRID:
            *out = section_layout::grid;
            return true;
        default:
            return false;
    }
}
