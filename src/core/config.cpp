#include "core/config.h"

#include "core/privileged.h"
#include "core/trigger.h"

#include <fmt/format.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

namespace {

bool valid_name(std::string_view name) {
    for (const char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) {
            return false;
        }
    }
    return !name.empty();
}

void add(std::vector<config_diagnostic> *diagnostics, u32 line, std::string message) {
    diagnostics->push_back(config_diagnostic{line, std::move(message)});
}

// a covered value with a rest is offered to its plugin, which judges the whole instance once it
// accepts. plugin messages are relative to the instance
void validate_privileged(
    const privileged_plugin &plugin, const config_instance &instance, std::size_t index,
    std::vector<config_diagnostic> *diagnostics) {
    const std::string_view value = instance.plugin;
    privileged_texts texts;
    std::string error;

    if (!privileged_check_rest(value, &error) || !plugin.accept(value, &texts, &error)) {
        add(diagnostics, instance.plugin_line, fmt::format("instances[{}].plugin: {}", index, error));
        return;
    }

    std::vector<config_diagnostic> found;
    plugin.validate(instance, &found);

    for (config_diagnostic &diagnostic : found) {
        add(diagnostics, diagnostic.line, fmt::format("instances[{}].{}", index, diagnostic.message));
    }
}

} // namespace

bool config_read_file(const std::string &path, std::size_t max_size, std::string *out, std::string *error) {
    std::FILE *file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        const int err = errno;
        *error = err == ENOENT ? std::string{"not found"} : fmt::format("cannot open: {}", std::strerror(err));
        return false;
    }
    char chunk[16384];
    bool ok = true;
    for (;;) {
        const std::size_t got = std::fread(chunk, 1, sizeof(chunk), file);
        if (got > max_size - std::min(out->size(), max_size)) {
            *error = fmt::format("larger than {} bytes", max_size);
            ok = false;
            break;
        }
        out->append(chunk, got);
        if (got < sizeof(chunk)) {
            if (std::ferror(file) != 0) {
                *error = "read error";
                ok = false;
            }
            break;
        }
    }
    std::fclose(file);
    return ok;
}

std::string config_format_diagnostic(std::string_view path, const config_diagnostic &diagnostic) {
    if (diagnostic.line == 0) {
        return fmt::format("{}: {}", path, diagnostic.message);
    }
    return fmt::format("{}:{}: {}", path, diagnostic.line, diagnostic.message);
}

bool config_validate(const config &cfg, privileged_table privileged, std::vector<config_diagnostic> *diagnostics) {
    const std::size_t before = diagnostics->size();
    for (std::size_t i = 0; i < cfg.instances.size(); ++i) {
        const config_instance &instance = cfg.instances[i];

        // an empty name or plugin was already reported by the conversion
        if (!instance.name.empty()) {
            if (!valid_name(instance.name)) {
                add(diagnostics, instance.line, fmt::format("instances[{}].name: must match [a-z0-9_-]+", i));
            }
            for (std::size_t j = 0; j < i; ++j) {
                if (cfg.instances[j].name == instance.name) {
                    add(diagnostics, instance.line,
                        fmt::format("instances[{}].name: '{}' is already used by instances[{}]", i, instance.name, j));
                    break;
                }
            }
        }

        const std::string_view plugin = instance.plugin;
        if (plugin.find('/') != std::string_view::npos) {
            add(diagnostics, instance.line, fmt::format("instances[{}].plugin: must be a base name without '/'", i));
        } else if (const privileged_plugin *covering = privileged_find(privileged, plugin); covering != nullptr) {
            validate_privileged(*covering, instance, i, diagnostics);
        }

        for (std::size_t t = 0; t < instance.triggers.size(); ++t) {
            const config_trigger &source = instance.triggers[t];

            // an empty pattern was already reported by the conversion
            if (source.match != trigger_match::regex || source.pattern.empty()) {
                continue;
            }

            trigger compiled;
            trigger_error error;

            if (!trigger_compile(source, &compiled, &error)) {
                add(diagnostics, source.pattern_line,
                    fmt::format(
                        "instances[{}].triggers[{}].pattern: invalid regex at offset {}: {}", i, t, error.offset,
                        error.message));
            }
        }
    }
    return diagnostics->size() == before;
}

bool config_load(
    const std::string &path, std::string_view home, privileged_table privileged, config *out,
    std::vector<std::string> *diagnostics) {
    std::string source;
    std::string error;
    if (!config_read_file(path, SIZE_MAX, &source, &error)) {
        diagnostics->push_back(config_format_diagnostic(path, config_diagnostic{0, error}));
        out->interface_backend = INTERFACE_BACKEND_DEFAULT;
        return false;
    }

    config cfg;
    std::vector<config_diagnostic> found;
    // validation runs on a partial conversion too, which reports every error in one pass
    config_parse(source, home, privileged, &cfg, &found);
    config_validate(cfg, privileged, &found);
    std::stable_sort(found.begin(), found.end(), [](const config_diagnostic &a, const config_diagnostic &b) {
        return a.line < b.line;
    });
    for (const config_diagnostic &diagnostic : found) {
        diagnostics->push_back(config_format_diagnostic(path, diagnostic));
    }
    if (!found.empty()) {
        // the backend applies before the window that shows these errors exists
        out->interface_backend = cfg.interface_backend;
        return false;
    }
    *out = std::move(cfg);
    return true;
}

u32 config_item_cap(const config &cfg, const config_instance &instance) {
    return instance.max_items != 0 ? instance.max_items : cfg.items_per_section;
}
