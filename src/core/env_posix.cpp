#include "core/env.h"

#include <cstdlib>

#include <unistd.h>

// POSIX leaves the declaration to the application
extern char **environ;

bool env_override(env_snapshot *snapshot, const char *name, const char *value) {
    if (env_find_original(*snapshot, name) == nullptr) {
        const char *current = std::getenv(name);
        snapshot->originals.push_back(env_original{name, current ? current : "", current != nullptr});
    }
    return ::setenv(name, value, 1) == 0;
}

std::vector<std::string> env_child_environment(const env_snapshot &snapshot) {
    return env_child_entries(snapshot, environ);
}
