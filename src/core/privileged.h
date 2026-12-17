#pragma once

#include "core/config.h"
#include "core/instance.h"
#include "core/plugin_abi.h"
#include "core/types.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// texts of an accepted plugin value, which help shows for the instance
struct privileged_texts final {
    std::string name;        // source text
    std::string description; // source text
    std::string domain;      // translation domain of both and of the plugin's other texts
};

struct privileged_match final {
    std::string_view query;
    u32 trigger_index = 0;
    std::span<const std::optional<std::string>> captures; // capture 0 is the whole match
};

// a source compiled into the host, outside the plugin ABI. it covers the plugin value equal to a
// root and every "<root>.<rest>". roots are non-empty, contain neither '.' nor '/', and no two
// plugins of one build share one. instances run on host workers like library plugins, and reach
// the host through the instance_* functions of core/instance.h with the instance token
struct privileged_plugin final {
    std::span<const std::string_view> roots;

    // config load and instance load, any thread. value is the whole plugin value, never "<root>."
    // with an empty rest. false with the reason the value isn't served
    bool (*accept)(std::string_view value, privileged_texts *out, std::string *error);

    // config load, after accept. judges triggers and settings_doc on the configuration alone.
    // messages start with a field path relative to the instance, such as "settings.x: ...", which
    // the host prefixes with the instance's
    void (*validate)(const config_instance &instance, std::vector<config_diagnostic> *out);

    // the instance's worker from here on, as the plugin ABI orders and discards calls. source is
    // the instance's configuration as validated, valid until destroy returns. a false return
    // disables the instance without a destroy call
    bool (*create)(kbl_instance *instance, const config_instance &source, void **state);

    // stops everything the instance started. a thread shared by several instances stops before
    // the destroy of the last of them returns
    void (*destroy)(void *state);
    void (*query)(void *state, u64 generation, const privileged_match &match);
    void (*visible)(void *state, u64 generation, std::span<const std::string> keys); // nullable
    invoke_disposition (*invoke)(void *state, std::string_view action_id, std::string_view item_key);
    // nullable without prompt actions. input is wiped once it returns
    invoke_disposition (*submit)(
        void *state, std::string_view action_id, std::string_view item_key, std::string_view input);
};

// the plugin covering value, "<root>." included, or nullptr for a library base name
const privileged_plugin *privileged_find(privileged_table table, std::string_view value);

// false with error for a covered value "<root>.", whose empty rest no plugin may accept
bool privileged_check_rest(std::string_view value, std::string *error);
