#include "core/diagnostics.h"

#include "core/log.h"

#include <fmt/format.h>

#include <utility>

std::string diagnostics_header(std::size_t count) {
    return fmt::format("{} {}", count, count == 1 ? "problem" : "problems");
}

void diagnostics_replace(std::vector<std::string> *list, std::vector<std::string> replacement) {
    *list = std::move(replacement);
    for (const std::string &message : *list) {
        log_write("", message);
    }
}

void diagnostics_add(std::vector<std::string> *list, std::string message) {
    log_write("", message);
    list->push_back(std::move(message));
}
