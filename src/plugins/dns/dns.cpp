#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"
#include "plugins/dns/dns_text.h"
#include "plugins/dns/dns_wait.h"

#include <ares.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr u32 DEFAULT_DEBOUNCE_MS = 300;
constexpr u32 DEFAULT_TIMEOUT_MS = 2000;
constexpr std::string_view DEFAULT_ICON = "internet-services";

// bounds how long a canceled lookup keeps waiting
constexpr u32 CANCEL_CHECK_MS = 50;

// c-ares retries within the deadline, each try gets a share of it
constexpr int RESOLVER_TRIES = 2;
constexpr u32 TRY_SHARE = 4;

constexpr u32 RECORD_ACTIONS = 6;
constexpr u32 RECORD_ARGS = 6; // title, ACE title, three lookup queries, zone line

struct dns_state final {
    const kbl_host *host;
    kbl_instance *instance;
    u32 debounce_ms = DEFAULT_DEBOUNCE_MS;
    u32 timeout_ms = DEFAULT_TIMEOUT_MS;
    std::string icon;
    u32 icon_kind = KBL_IMAGE_ICON;
};

bool dns_create(const kbl_host *host, kbl_instance *instance, void **state) {
    dns_state *s = new (std::nothrow) dns_state{};
    if (s == nullptr) {
        host->log(instance, str_from("out of memory"));
        return false;
    }
    s->host = host;
    s->instance = instance;

    std::string error;
    const bool read = str_setting_int(host, instance, "debounce_ms", 0, &s->debounce_ms, &error) &&
                      str_setting_int(host, instance, "timeout_ms", 1, &s->timeout_ms, &error) &&
                      str_setting_image(host, instance, "icon", DEFAULT_ICON, &s->icon, &s->icon_kind, &error);
    if (!read) {
        host->log(instance, str_from(error));
        delete s;
        return false;
    }

    *state = s;
    return true;
}

void dns_destroy(void *state) {
    delete static_cast<dns_state *>(state);
}

kbl_item plain_item(const dns_state &s, std::string_view key, std::string_view title) {
    kbl_item item{};
    item.key = str_from(key);
    item.title = str_from(title);
    item.image = str_from(s.icon);
    item.image_kind = s.icon_kind;
    return item;
}

void suggest(const dns_state &s, u64 generation, const kbl_match &match) {
    const bool set = match.capture_count > 1 && match.capture_set[1];
    const std::optional<std::string_view> partial =
        set ? std::optional<std::string_view>{str_view(match.captures[1])} : std::nullopt;
    const std::string_view prefix = partial.value_or("");
    const std::string_view query = str_view(match.query);

    std::vector<std::string_view> types;
    const auto offer = [&types, prefix](std::string_view name) {
        if (prefix.size() <= name.size() && str_ascii_iequal(name.substr(0, prefix.size()), prefix)) {
            types.push_back(name);
        }
    };
    for (const dns_type &type : DNS_TYPES) {
        offer(type.name);
    }

    offer(DNS_IDN_TYPE);
    // IDN is no record type, which its name alone doesn't tell
    const std::string idn_subtitle =
        types.empty() || types.back() != DNS_IDN_TYPE
            ? std::string{}
            : str_translate(s.host, s.instance, "Convert between Unicode and punycode without a lookup");

    std::vector<std::string> completions(types.size());
    std::vector<kbl_item> items(types.size());
    for (std::size_t i = 0; i < types.size(); ++i) {
        completions[i] = dns_suggestion_completion(query, partial, types[i]);
        items[i] = plain_item(s, types[i], types[i]);
        items[i].completion = str_from(completions[i]);
        if (types[i] == DNS_IDN_TYPE) {
            items[i].subtitle = str_from(idn_subtitle);
        }
    }

    if (!items.empty()) {
        s.host->push_items(s.instance, generation, items.data(), static_cast<u32>(items.size()));
    }
}

struct lookup_result final {
    bool done = false;
    ares_status_t status = ARES_SUCCESS;
    ares_dns_record_t *response = nullptr; // owned
};

void on_response(void *arg, ares_status_t status, std::size_t, const ares_dns_record_t *response) {
    lookup_result &result = *static_cast<lookup_result *>(arg);
    result.done = true;
    result.status = status;
    if (response != nullptr && result.response == nullptr) {
        result.response = ares_dns_record_duplicate(response);
    }
}

void on_socket_state(void *data, ares_socket_t fd, int readable, int writable) {
    std::vector<dns_socket> &sockets = *static_cast<std::vector<dns_socket> *>(data);
    const auto it = std::find_if(sockets.begin(), sockets.end(), [fd](const dns_socket &socket) {
        return socket.fd == fd;
    });
    if (readable == 0 && writable == 0) {
        if (it != sockets.end()) {
            sockets.erase(it);
        }
        return;
    }
    if (it != sockets.end()) {
        it->write = writable != 0;
    } else {
        sockets.push_back(dns_socket{fd, writable != 0});
    }
}

// the response code of a status that c-ares reports in place of the response carrying it
std::optional<ares_dns_rcode_t> rcode_of(ares_status_t status) {
    switch (status) {
        case ARES_ENODATA:
            return ARES_RCODE_NOERROR;
        case ARES_EFORMERR:
            return ARES_RCODE_FORMERR;
        case ARES_ESERVFAIL:
            return ARES_RCODE_SERVFAIL;
        case ARES_ENOTFOUND:
            return ARES_RCODE_NXDOMAIN;
        case ARES_ENOTIMP:
            return ARES_RCODE_NOTIMP;
        case ARES_EREFUSED:
            return ARES_RCODE_REFUSED;
        default:
            return std::nullopt;
    }
}

void report_failure(const dns_state &s, u64 generation, ares_status_t status, std::string_view name) {
    const kbl_arg args[] = {{str_from("name"), str_from(name)}};
    const std::string_view cause = ares_strerror(status);
    switch (status) {
        case ARES_ENOSERVER:
            str_report(s.host, s.instance, generation, "No DNS resolver is configured", {}, cause);
            break;
        case ARES_ETIMEOUT:
            str_report(s.host, s.instance, generation, "The lookup of {name} timed out", args, cause);
            break;
        case ARES_ECONNREFUSED:
            str_report(s.host, s.instance, generation, "The DNS resolvers are unreachable", {}, cause);
            break;
        case ARES_EBADRESP:
            str_report(s.host, s.instance, generation, "The DNS response for {name} is malformed", args, cause);
            break;
        case ARES_EBADNAME:
            str_report(s.host, s.instance, generation, "{name} is not a valid domain name", args, cause);
            break;
        default:
            str_report(s.host, s.instance, generation, "The lookup of {name} failed", args, cause);
            break;
    }
}

// the response to one lookup, owned by the caller. null after reporting a failure, or when the
// generation was canceled
ares_dns_record_t *look_up(const dns_state &s, u64 generation, const std::string &name, ares_dns_rec_type_t type) {
    std::vector<dns_socket> sockets;
    ares_options options{};
    // without a configured resolver, c-ares would fall back to one on localhost
    options.flags = ARES_FLAG_EDNS | ARES_FLAG_NO_DFLT_SVR;
    options.timeout = static_cast<int>(std::max<u32>(s.timeout_ms / TRY_SHARE, 1));
    options.tries = RESOLVER_TRIES;
    options.maxtimeout = static_cast<int>(s.timeout_ms);
    options.sock_state_cb = on_socket_state;
    options.sock_state_cb_data = &sockets;
    const int mask =
        ARES_OPT_FLAGS | ARES_OPT_TIMEOUTMS | ARES_OPT_TRIES | ARES_OPT_MAXTIMEOUTMS | ARES_OPT_SOCK_STATE_CB;

    ares_channel_t *channel = nullptr;
    const int init = ares_init_options(&channel, &options, mask);
    if (init != ARES_SUCCESS) {
        report_failure(s, generation, static_cast<ares_status_t>(init), name);
        return nullptr;
    }

    // destroying the channel completes pending queries through on_response, which needs result
    lookup_result result;
    const auto result_guard = scope_guard{[&result] {
        ares_dns_record_destroy(result.response);
    }};
    const auto channel_guard = scope_guard{[channel] {
        ares_destroy(channel);
    }};

    const ares_status_t sent =
        ares_query_dnsrec(channel, name.c_str(), ARES_CLASS_IN, type, on_response, &result, nullptr);
    if (sent != ARES_SUCCESS && !result.done) {
        result.done = true;
        result.status = sent;
    }

    using clock = std::chrono::steady_clock;
    const clock::time_point deadline = clock::now() + std::chrono::milliseconds{s.timeout_ms};
    std::vector<ares_fd_events_t> events;

    while (!result.done) {
        if (s.host->is_canceled(s.instance, generation)) {
            ares_cancel(channel);
            return nullptr;
        }
        const clock::time_point now = clock::now();
        if (now >= deadline) {
            ares_cancel(channel);
            result.status = ARES_ETIMEOUT;
            break;
        }

        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - now).count();
        const u32 wait_ms = static_cast<u32>(std::min<s64>(CANCEL_CHECK_MS, remaining));

        events.clear();
        std::string cause;
        if (!dns_wait_sockets(channel, sockets, wait_ms, &events, &cause)) {
            ares_cancel(channel);
            const kbl_arg args[] = {{str_from("name"), str_from(name)}};
            str_report(s.host, s.instance, generation, "The lookup of {name} failed", args, cause);
            return nullptr;
        }
        // also handles the timeouts and retries that are due
        ares_process_fds(channel, events.data(), events.size(), ARES_PROCESS_FLAG_NONE);
    }

    if (result.response == nullptr) {
        const std::optional<ares_dns_rcode_t> rcode = rcode_of(result.status);
        if (!rcode.has_value() ||
            ares_dns_record_create(&result.response, 0, ARES_FLAG_QR, ARES_OPCODE_QUERY, *rcode) != ARES_SUCCESS) {
            report_failure(s, generation, result.status, name);
            return nullptr;
        }
    }

    ares_dns_record_t *response = result.response;
    result.response = nullptr;
    return response;
}

// the translated action labels every record item shares
struct record_texts final {
    std::string copy;
    std::string copy_ace;
    std::string look_up_a;
    std::string look_up_aaaa;
    std::string look_up_ptr;
    std::string copy_zone;
};

record_texts translate_texts(const dns_state &s) {
    record_texts texts;
    texts.copy = str_translate(s.host, s.instance, "Copy");
    texts.copy_ace = str_translate(s.host, s.instance, "Copy as punycode");
    texts.look_up_a = str_translate(s.host, s.instance, "Look up A");
    texts.look_up_aaaa = str_translate(s.host, s.instance, "Look up AAAA");
    texts.look_up_ptr = str_translate(s.host, s.instance, "Look up PTR");
    texts.copy_zone = str_translate(s.host, s.instance, "Copy as zone line");
    return texts;
}

// the query text in front of the lookup trigger's type, nullopt when the query doesn't end in it
std::optional<std::string_view> query_prefix(const kbl_match &match) {
    return dns_lookup_prefix(str_view(match.query), str_view(match.captures[1]), str_view(match.captures[2]));
}

std::string lookup_query(std::string_view prefix, std::string_view type, std::string_view target) {
    return std::string{prefix}.append(type).append(" ").append(target);
}

void push_rows(const dns_state &s, u64 generation, const kbl_match &match, const dns_rows &rows) {
    const record_texts texts = translate_texts(s);
    const std::optional<std::string_view> prefix = query_prefix(match);

    const u32 cap = s.host->item_cap(s.instance);
    const std::size_t record_count = std::min<std::size_t>(rows.records.size(), cap);

    // sized up front, items point into every one of these
    std::vector<std::string> keys(record_count);
    std::vector<std::string> queries(record_count * 3);
    std::vector<kbl_str> args(record_count * RECORD_ARGS);
    std::vector<kbl_action> actions(record_count * RECORD_ACTIONS);
    std::vector<kbl_item> items;
    items.reserve(record_count + 1);

    if (!rows.outcome.empty()) {
        items.push_back(plain_item(s, rows.outcome, rows.outcome));
    }

    for (std::size_t i = 0; i < record_count; ++i) {
        const dns_record_row &row = rows.records[i];
        keys[i] = std::to_string(row.position);

        kbl_str *row_args = &args[i * RECORD_ARGS];
        kbl_action *row_actions = &actions[i * RECORD_ACTIONS];
        u32 count = 0;
        const auto add = [row_args, row_actions, &count](const std::string &label, u32 kind, std::string_view arg) {
            row_args[count] = str_from(arg);
            kbl_action &action = row_actions[count];
            action.label = str_from(label);
            action.kind = kind;
            action.args = &row_args[count];
            action.arg_count = 1;
            ++count;
        };

        add(texts.copy, KBL_ACTION_COPY, row.title);
        if (row.ace_title != row.title) {
            add(texts.copy_ace, KBL_ACTION_COPY, row.ace_title);
        }
        if (prefix.has_value() && !row.target.empty()) {
            queries[i * 3 + 0] = lookup_query(*prefix, "A", row.target);
            queries[i * 3 + 1] = lookup_query(*prefix, "AAAA", row.target);
            add(texts.look_up_a, KBL_ACTION_SET_QUERY, queries[i * 3 + 0]);
            add(texts.look_up_aaaa, KBL_ACTION_SET_QUERY, queries[i * 3 + 1]);
        }
        if (prefix.has_value() && !row.address.empty()) {
            queries[i * 3 + 2] = lookup_query(*prefix, "PTR", row.address);
            add(texts.look_up_ptr, KBL_ACTION_SET_QUERY, queries[i * 3 + 2]);
        }
        add(texts.copy_zone, KBL_ACTION_COPY, row.zone_line);

        kbl_item item = plain_item(s, keys[i], row.title);
        item.subtitle = str_from(row.subtitle);
        item.actions = row_actions;
        item.action_count = count;
        items.push_back(item);
    }

    if (!items.empty()) {
        s.host->push_items(s.instance, generation, items.data(), static_cast<u32>(items.size()));
    }
}

// the IDN pseudo-type: one item with the converted name as title and the input as subtitle. Tab
// swaps the name in the query for the converted one, which the next conversion turns back
void convert(const dns_state &s, u64 generation, const kbl_match &match) {
    const std::string_view name = str_view(match.captures[2]);
    std::string converted;
    if (!dns_idn_convert(name, &converted)) {
        const kbl_arg args[] = {{str_from("name"), str_from(name)}};
        str_report(s.host, s.instance, generation, "{name} is not a valid internationalized domain name", args);
        return;
    }

    // a non-ASCII name converts to punycode. an ASCII name converts to an IDN unless it holds no
    // punycode label, which leaves it ASCII and in neither form alone
    const std::string_view label_source = !str_ascii_only(name)        ? "Copy punycode"
                                          : !str_ascii_only(converted) ? "Copy IDN"
                                                                       : "Copy";
    const std::string label = str_translate(s.host, s.instance, label_source);
    const kbl_str copy_arg = str_from(converted);
    kbl_action copy{};
    copy.label = str_from(label);
    copy.kind = KBL_ACTION_COPY;
    copy.args = &copy_arg;
    copy.arg_count = 1;

    const bool changed = name != converted;
    const std::optional<std::string_view> prefix = query_prefix(match);
    const std::string completion =
        changed && prefix.has_value() ? lookup_query(*prefix, DNS_IDN_TYPE, converted) : std::string{};

    kbl_item item = plain_item(s, converted, converted);
    item.subtitle = str_from(changed ? name : std::string_view{});
    item.completion = str_from(completion);
    item.actions = &copy;
    item.action_count = 1;
    s.host->push_items(s.instance, generation, &item, 1);
}

void lookup(const dns_state &s, u64 generation, const kbl_match &match) {
    const std::string_view type_text = str_view(match.captures[1]);
    const std::string_view domain = str_view(match.captures[2]);

    // a local conversion, which has no lookup to debounce
    if (str_ascii_iequal(type_text, DNS_IDN_TYPE)) {
        convert(s, generation, match);
        return;
    }

    if (!s.host->wait(s.instance, generation, s.debounce_ms)) {
        return;
    }

    const dns_type *type = dns_type_find(type_text);
    if (type == nullptr) {
        const kbl_arg args[] = {{str_from("type"), str_from(type_text)}};
        str_report(s.host, s.instance, generation, "Unknown record type {type}", args);
        return;
    }

    std::string name;
    if (!dns_query_name(domain, type->value, &name)) {
        const kbl_arg args[] = {{str_from("name"), str_from(domain)}};
        str_report(s.host, s.instance, generation, "{name} is not a valid domain name", args);
        return;
    }

    ares_dns_record_t *response = look_up(s, generation, name, type->value);
    if (response == nullptr) {
        return;
    }
    const auto response_guard = scope_guard{[response] {
        ares_dns_record_destroy(response);
    }};

    std::vector<std::string> skipped;
    const dns_rows rows = dns_response_rows(response, type->value, name, &skipped);
    for (const std::string &line : skipped) {
        s.host->log(s.instance, str_from(line));
    }
    push_rows(s, generation, match, rows);
}

void dns_query(void *state, u64 generation, const kbl_match *match) {
    const dns_state &s = *static_cast<const dns_state *>(state);
    s.host->set_layout(s.instance, generation, KBL_LAYOUT_LIST);

    // the lookup trigger is the one whose second group is set, whatever the trigger order
    if (match->capture_count > 2 && match->capture_set[1] && match->capture_set[2]) {
        lookup(s, generation, *match);
    } else {
        suggest(s, generation, *match);
    }
}

u32 dns_invoke(void *, kbl_str, kbl_str) {
    return KBL_INVOKE_HIDE;
}

constexpr kbl_plugin DNS_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("dns");
    plugin.name = str_from("DNS lookup");
    plugin.description = str_from("Look up DNS records by type");
    plugin.create = dns_create;
    plugin.destroy = dns_destroy;
    plugin.query = dns_query;
    plugin.invoke = dns_invoke;
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &DNS_PLUGIN;
}
