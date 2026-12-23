#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"

#include <cstddef>
#include <new>
#include <span>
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
constexpr status_code HTTP_CODES[] = {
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

// RFC 5321 section 4.2.3 and RFC 7504, without the leading <domain> and the parenthesized remarks
constexpr status_code SMTP_CODES[] = {
    {"211", "System status, or system help reply"},
    {"214", "Help message"},
    {"220", "Service ready"},
    {"221", "Service closing transmission channel"},
    {"250", "Requested mail action okay, completed"},
    {"251", "User not local; will forward to <forward-path>"},
    {"252", "Cannot VRFY user, but will accept message and attempt delivery"},
    {"354", "Start mail input; end with <CRLF>.<CRLF>"},
    {"421", "Service not available, closing transmission channel"},
    {"450", "Requested mail action not taken: mailbox unavailable"},
    {"451", "Requested action aborted: local error in processing"},
    {"452", "Requested action not taken: insufficient system storage"},
    {"455", "Server unable to accommodate parameters"},
    {"500", "Syntax error, command unrecognized"},
    {"501", "Syntax error in parameters or arguments"},
    {"502", "Command not implemented"},
    {"503", "Bad sequence of commands"},
    {"504", "Command parameter not implemented"},
    {"521", "Host does not accept mail"},
    {"550", "Requested action not taken: mailbox unavailable"},
    {"551", "User not local; please try <forward-path>"},
    {"552", "Requested mail action aborted: exceeded storage allocation"},
    {"553", "Requested action not taken: mailbox name not allowed"},
    {"554", "Transaction failed"},
    {"555", "MAIL FROM/RCPT TO parameters not recognized or not implemented"},
    {"556", "Domain does not accept mail"},
};

struct status_codes_state final {
    const kbl_host *host;
    kbl_instance *instance;
    std::span<const status_code> codes; // the table of the instance's protocol
};

// false for a missing or unknown protocol
bool read_protocol(const kbl_host *host, kbl_instance *instance, std::span<const status_code> *codes) {
    kbl_str value{};
    if (!host->setting(instance, str_from("protocol"), 0, &value)) {
        return false;
    }
    if (str_view(value) == "http") {
        *codes = HTTP_CODES;
        return true;
    }
    if (str_view(value) == "smtp") {
        *codes = SMTP_CODES;
        return true;
    }
    return false;
}

bool all_digits(std::string_view text) {
    for (const char c : text) {
        if (!str_ascii_digit(c)) {
            return false;
        }
    }
    return true;
}

bool status_matches(const status_codes_state &s, const status_code &status, std::string_view filter) {
    if (!filter.empty() && all_digits(filter)) {
        return status.code.starts_with(filter);
    }
    const kbl_str field = str_from(status.name);
    return s.host->filter_match(str_from(filter), &field, 1);
}

bool status_codes_create(const kbl_host *host, kbl_instance *instance, void **state) {
    std::span<const status_code> codes;
    if (!read_protocol(host, instance, &codes)) {
        host->log(instance, str_from("protocol: missing or invalid value (http, smtp)"));
        return false;
    }
    *state = new (std::nothrow) status_codes_state{host, instance, codes};
    if (*state == nullptr) {
        host->log(instance, str_from("out of memory"));
        return false;
    }
    return true;
}

void status_codes_destroy(void *state) {
    delete static_cast<status_codes_state *>(state);
}

void status_codes_query(void *state, u64 generation, const kbl_match *match) {
    const status_codes_state &s = *static_cast<const status_codes_state *>(state);
    const bool captured = match->capture_count > 1 && match->capture_set[1];
    const std::string_view filter = captured ? str_trim(str_view(match->captures[1])) : std::string_view{};
    const std::string label = str_translate(s.host, s.instance, "Copy");

    // payloads and actions are sized up front, items point into both
    std::vector<const status_code *> matched;
    for (const status_code &status : s.codes) {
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

u32 status_codes_invoke(void *, kbl_str, kbl_str) {
    return KBL_INVOKE_HIDE;
}

constexpr kbl_plugin STATUS_CODES_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("status-codes");
    plugin.name = str_from("Status codes");
    plugin.description = str_from("Look up HTTP or SMTP status codes by number or name");
    plugin.create = status_codes_create;
    plugin.destroy = status_codes_destroy;
    plugin.query = status_codes_query;
    plugin.invoke = status_codes_invoke;
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &STATUS_CODES_PLUGIN;
}
