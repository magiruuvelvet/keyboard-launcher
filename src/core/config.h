#pragma once

#include "core/types.h"
#include "plugin_abi.h"

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// see core/privileged.h
struct privileged_plugin;
using privileged_table = std::span<const privileged_plugin *const>;

enum class trigger_match {
    any,
    prefix,
    regex,
};

enum class private_dir_kind {
    temporary,
    persistent,
};

// lines are 1-based, 0 means none applies
struct config_trigger final {
    trigger_match match = trigger_match::any;
    std::string pattern;
    std::string completion; // regex only, the query the builtin help command offers for the trigger
    u32 line = 0;
    u32 pattern_line = 0;
};

// a scalar setting has exactly one value
struct config_setting final {
    std::string key;
    std::vector<std::string> values;
};

struct config_instance final {
    std::string name;
    std::string title;
    std::string plugin;
    u32 max_items = 0; // 0 takes limits.items_per_section
    private_dir_kind private_dir = private_dir_kind::temporary;
    bool show_highlights = false;
    std::vector<config_trigger> triggers;
    std::vector<config_setting> settings; // empty for a privileged plugin's value
    // set exactly for a privileged plugin's value. the settings tree with configuration file lines,
    // a mapping or, for absent or null settings, a null root
    std::shared_ptr<const kbl_yaml_doc> settings_doc;
    u32 line = 0;
    u32 plugin_line = 0;
};

// values of interface.backend. "auto" leaves the choice to the UI toolkit
constexpr std::string_view INTERFACE_BACKEND_AUTO = "auto";
constexpr std::string_view INTERFACE_BACKEND_NAMES[] = {INTERFACE_BACKEND_AUTO, "xcb"};

// X11 permits placing and activating the window on demand, which Wayland forbids to ordinary clients
#if defined(KBD_LAUNCHER_PLATFORM_LINUX) || defined(KBD_LAUNCHER_PLATFORM_BSD)
constexpr std::string_view INTERFACE_BACKEND_DEFAULT = "xcb";
#else
constexpr std::string_view INTERFACE_BACKEND_DEFAULT = INTERFACE_BACKEND_AUTO;
#endif

struct config final {
    std::string_view interface_backend = INTERFACE_BACKEND_DEFAULT; // one of INTERFACE_BACKEND_NAMES
    u32 window_width = 810;
    u32 window_max_height = 640;
    f64 window_top = 1.0 / 3.0;
    bool hide_on_focus_loss = true;
    u32 hide_on_focus_loss_delay_ms = 0; // 0 hides right away
    std::string language;                // a canonical tag, empty for auto
    bool pointer_events = true;
    bool middle_click_paste = false;
    u32 items_per_section = 100;
    u32 sensitive_clear_seconds = 45;
    u32 copy_hide_delay_ms = 0;            // 0 hides right away
    std::vector<std::string> plugin_paths; // absolute, "~" expanded
    std::vector<config_instance> instances;
};

struct config_diagnostic final {
    u32 line = 0;
    std::string message;
};

// appends the file's bytes to out. false with error when it is missing, unreadable or larger than
// max_size, in which case out holds a partial read
bool config_read_file(const std::string &path, std::size_t max_size, std::string *out, std::string *error);

// "<path>:<line>: <message>", or "<path>: <message>" without a line
std::string config_format_diagnostic(std::string_view path, const config_diagnostic &diagnostic);

// converts YAML source into out, which starts from the defaults. checks structure, types, keys,
// value formats and ranges. a syntax error stops at the first diagnostic. home expands "~" in
// plugin_paths. an instance whose plugin value privileged covers keeps its settings as a tree.
// true when no diagnostic was appended
bool config_parse(
    std::string_view source, std::string_view home, privileged_table privileged, config *out,
    std::vector<config_diagnostic> *diagnostics);

// rules across fields and instances that the YAML structure does not show, and the privileged
// plugins' judgment of the values they cover. true when no diagnostic was appended
bool config_validate(const config &cfg, privileged_table privileged, std::vector<config_diagnostic> *diagnostics);

// reads, parses and validates path. a missing or unreadable file is a diagnostic. out is written
// in full on success. on failure, only interface_backend is written: the file's value when that
// key converted, the default otherwise. diagnostics receive formatted lines ordered by line number
bool config_load(
    const std::string &path, std::string_view home, privileged_table privileged, config *out,
    std::vector<std::string> *diagnostics);

u32 config_item_cap(const config &cfg, const config_instance &instance);
