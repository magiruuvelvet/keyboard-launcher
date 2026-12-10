#include "core/spawn.h"

#include <string>
#include <vector>

std::vector<std::string> spawn_open_argv(const std::string &target) {
    return {"xdg-open", target};
}
