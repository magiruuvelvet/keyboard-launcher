#include "core/plugin_loader.h"

#include "core/paths.h"

#include <fmt/format.h>

#include <memory>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include <dlfcn.h>
#include <sys/stat.h>

struct plugin_library final {
    void *handle;
};

void plugin_library_close::operator()(plugin_library *library) const {
    ::dlclose(library->handle);
    delete library;
}

namespace {

std::string dl_failure() {
    const char *message = ::dlerror();
    return message != nullptr ? std::string{message} : std::string{"unknown dynamic loader error"};
}

} // namespace

std::string plugin_file_name(std::string_view base_name) {
    return fmt::format("{}.so", base_name);
}

bool plugin_load(
    std::span<const std::string> search_dirs, std::string_view base_name, plugin_module *out, std::string *error) {
    const std::string file = plugin_file_name(base_name);
    plugin_module module;

    for (const std::string &dir : search_dirs) {
        std::string candidate = paths_join(dir, file);
        struct stat st{};
        if (::stat(candidate.c_str(), &st) == 0) {
            module.path = std::move(candidate);
            break;
        }
    }

    if (module.path.empty()) {
        *error = fmt::format("{} not found in plugin_paths", file);
        return false;
    }

    // RTLD_NOW reports unresolved symbols here instead of aborting at the first call
    void *handle = ::dlopen(module.path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle == nullptr) {
        *error = fmt::format("{}: {}", module.path, dl_failure());
        return false;
    }

    module.library.reset(new (std::nothrow) plugin_library{handle});
    if (module.library == nullptr) {
        ::dlclose(handle);
        *error = fmt::format("{}: out of memory", module.path);
        return false;
    }

    // clears a stale error, which keeps a failed lookup from reporting an older one
    ::dlerror();
    void *symbol = ::dlsym(handle, KBL_PLUGIN_ENTRY_SYMBOL);
    if (symbol == nullptr) {
        *error = fmt::format("{}: {}", module.path, dl_failure());
        return false;
    }

    // POSIX guarantees that a dlsym result converts to the function pointer type of the symbol
    const auto entry = reinterpret_cast<kbl_plugin_entry_fn>(symbol);
    module.descriptor = entry();

    std::string detail;
    if (!plugin_read_descriptor(module.descriptor, &module.info, &detail)) {
        *error = fmt::format("{}: {}", module.path, detail);
        return false;
    }

    *out = std::move(module);
    return true;
}
