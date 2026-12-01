#pragma once

#include "core/plugin_abi.h"

#include <memory>
#include <span>
#include <string>
#include <string_view>

// opaque platform library handle
struct plugin_library;

struct plugin_library_close final {
    void operator()(plugin_library *library) const;
};

// host copies of the descriptor strings
struct plugin_info final {
    std::string id;
    std::string name;
    std::string description;
};

// descriptor points into the library and stays valid while library is open
struct plugin_module final {
    std::unique_ptr<plugin_library, plugin_library_close> library;
    const kbl_plugin *descriptor = nullptr;
    std::string path;
    plugin_info info;
};

// the platform's library file name for a configured base name
std::string plugin_file_name(std::string_view base_name);

// reads abi_version before any other field, since the layout behind it belongs to that version.
// rejects another ABI version, a null create, destroy, query or invoke, and a string that is
// null with a length, longer than KBL_MAX_STR_LEN or not valid UTF-8
bool plugin_read_descriptor(const kbl_plugin *descriptor, plugin_info *out, std::string *error);

// loads the first file named plugin_file_name(base_name) in search_dirs, in order. a file that
// exists but fails to load or to pass plugin_read_descriptor ends the search, and the error then
// starts with its path. out is only written on success
bool plugin_load(
    std::span<const std::string> search_dirs, std::string_view base_name, plugin_module *out, std::string *error);
