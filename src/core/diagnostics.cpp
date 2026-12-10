#include "core/diagnostics.h"

#include "core/i18n.h"
#include "core/log.h"

#include <string>
#include <utility>

std::string diagnostics_header(std::size_t count) {
    i18n_message message;
    message.context = "diagnostics header";
    message.singular = "{count} problem";
    message.plural = "{count} problems";
    message.count = count;
    std::string out;
    i18n_translate(I18N_HOST_DOMAIN, message, &out);
    return out;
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
