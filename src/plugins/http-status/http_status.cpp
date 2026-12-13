#include "core/plugin_abi.h"
#include "core/str.h"
#include "core/types.h"

#include <cstddef>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct status_code final {
    std::string_view code;
    std::string_view name;
};

// the permanent entries of the IANA HTTP Status Code Registry, without (Unused) and temporary ones
// https://www.iana.org/assignments/http-status-codes/http-status-codes.txt
constexpr status_code STATUS_CODES[] = {
    {"100", "Continue"},
    {"101", "Switching Protocols"},
    {"102", "Processing"},
    {"103", "Early Hints"},
    {"200", "OK"},
    {"201", "Created"},
    {"202", "Accepted"},
    {"203", "Non-Authoritative Information"},
    {"204", "No Content"},
    {"205", "Reset Content"},
    {"206", "Partial Content"},
    {"207", "Multi-Status"},
    {"208", "Already Reported"},
    {"226", "IM Used"},
    {"300", "Multiple Choices"},
    {"301", "Moved Permanently"},
    {"302", "Found"},
    {"303", "See Other"},
    {"304", "Not Modified"},
    {"305", "Use Proxy"},
    {"307", "Temporary Redirect"},
    {"308", "Permanent Redirect"},
    {"400", "Bad Request"},
    {"401", "Unauthorized"},
    {"402", "Payment Required"},
    {"403", "Forbidden"},
    {"404", "Not Found"},
    {"405", "Method Not Allowed"},
    {"406", "Not Acceptable"},
    {"407", "Proxy Authentication Required"},
    {"408", "Request Timeout"},
    {"409", "Conflict"},
    {"410", "Gone"},
    {"411", "Length Required"},
    {"412", "Precondition Failed"},
    {"413", "Content Too Large"},
    {"414", "URI Too Long"},
    {"415", "Unsupported Media Type"},
    {"416", "Range Not Satisfiable"},
    {"417", "Expectation Failed"},
    {"421", "Misdirected Request"},
    {"422", "Unprocessable Content"},
    {"423", "Locked"},
    {"424", "Failed Dependency"},
    {"425", "Too Early"},
    {"426", "Upgrade Required"},
    {"428", "Precondition Required"},
    {"429", "Too Many Requests"},
    {"431", "Request Header Fields Too Large"},
    {"451", "Unavailable For Legal Reasons"},
    {"500", "Internal Server Error"},
    {"501", "Not Implemented"},
    {"502", "Bad Gateway"},
    {"503", "Service Unavailable"},
    {"504", "Gateway Timeout"},
    {"505", "HTTP Version Not Supported"},
    {"506", "Variant Also Negotiates"},
    {"507", "Insufficient Storage"},
    {"508", "Loop Detected"},
    {"510", "Not Extended"},
    {"511", "Network Authentication Required"},
};

struct http_status_state final {
    const kbl_host *host;
    kbl_instance *instance;
};

bool all_digits(std::string_view text) {
    for (const char c : text) {
        if (!str_ascii_digit(c)) {
            return false;
        }
    }
    return true;
}

bool status_matches(const http_status_state &s, const status_code &status, std::string_view filter) {
    if (!filter.empty() && all_digits(filter)) {
        return status.code.starts_with(filter);
    }
    const kbl_str field = str_from(status.name);
    return s.host->filter_match(str_from(filter), &field, 1);
}

bool http_status_create(const kbl_host *host, kbl_instance *instance, void **state) {
    *state = new (std::nothrow) http_status_state{host, instance};
    if (*state == nullptr) {
        host->log(instance, str_from("out of memory"));
        return false;
    }
    return true;
}

void http_status_destroy(void *state) {
    delete static_cast<http_status_state *>(state);
}

void http_status_query(void *state, u64 generation, const kbl_match *match) {
    const http_status_state &s = *static_cast<const http_status_state *>(state);
    const bool captured = match->capture_count > 1 && match->capture_set[1];
    const std::string_view filter = captured ? str_trim(str_view(match->captures[1])) : std::string_view{};
    const std::string label = str_translate(s.host, s.instance, "Copy");

    // payloads and actions are sized up front, items point into both
    std::vector<const status_code *> matched;
    for (const status_code &status : STATUS_CODES) {
        if (status_matches(s, status, filter)) {
            matched.push_back(&status);
        }
    }
    std::vector<std::string> payloads(matched.size());
    std::vector<kbl_str> payload_strs(matched.size());
    std::vector<kbl_action> actions(matched.size());
    std::vector<kbl_item> items(matched.size());

    for (std::size_t i = 0; i < matched.size(); ++i) {
        const status_code &status = *matched[i];
        payloads[i].append(status.code).append(" ").append(status.name);
        payload_strs[i] = str_from(payloads[i]);

        kbl_action &action = actions[i];
        action.label = str_from(label);
        action.kind = KBL_ACTION_COPY;
        action.args = &payload_strs[i];
        action.arg_count = 1;

        kbl_item &item = items[i];
        item.key = str_from(status.code);
        item.title = str_from(status.code);
        item.subtitle = str_from(status.name);
        item.actions = &action;
        item.action_count = 1;
    }

    if (!items.empty()) {
        s.host->push_items(s.instance, generation, items.data(), static_cast<u32>(items.size()));
    }
}

u32 http_status_invoke(void *, kbl_str, kbl_str) {
    return KBL_INVOKE_HIDE;
}

constexpr kbl_plugin HTTP_STATUS_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("http-status");
    plugin.name = str_from("HTTP status codes");
    plugin.description = str_from("Look up HTTP status codes by number or name");
    plugin.create = http_status_create;
    plugin.destroy = http_status_destroy;
    plugin.query = http_status_query;
    plugin.invoke = http_status_invoke;
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &HTTP_STATUS_PLUGIN;
}
