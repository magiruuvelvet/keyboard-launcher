#include "core/plugin_abi.h"
#include "core/str.h"
#include "core/types.h"

#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <mutex>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view DEFAULT_URI = "qemu:///system";
constexpr std::string_view DEFAULT_VIEWER = "virt-viewer";
constexpr std::string_view SEPARATOR = " \xC2\xB7 "; // U+00B7 MIDDLE DOT

constexpr kbl_str BOOT_ID = str_from("boot");
constexpr kbl_str SHUTDOWN_ID = str_from("shutdown");
constexpr kbl_str REBOOT_ID = str_from("reboot");
constexpr kbl_str FORCE_OFF_ID = str_from("force-off");
constexpr u32 MAX_DOMAIN_ACTIONS = 8;
constexpr u32 VIEWER_EXTRA_ARGS = 4; // --connect <uri> --attach <name>

// indexes IMAGE_SETTINGS and virsh_state::images
enum class domain_state {
    running,
    paused,
    suspended,
    crashed,
    stopped,
};

constexpr u32 DOMAIN_STATE_COUNT = 5;

struct image_setting final {
    std::string_view key;
    std::string_view default_name;
    std::string_view label; // the subtitle's state
};

constexpr image_setting IMAGE_SETTINGS[DOMAIN_STATE_COUNT] = {
    {"icon_running", "media-playback-playing", "Running"},
    {"icon_paused", "media-playback-paused", "Paused"},
    {"icon_suspended", "system-suspend", "Suspended"},
    {"icon_crashed", "dialog-error", "Crashed"},
    {"icon_stopped", "media-playback-stopped", "Stopped"},
};

struct domain_image final {
    std::string ref;
    u32 kind = KBL_IMAGE_ICON;
};

struct virsh_state final {
    const kbl_host *host;
    kbl_instance *instance;
    std::string uri;
    std::vector<std::string> viewer;
    domain_image images[DOMAIN_STATE_COUNT];
    u64 generation = 0; // of the latest query, which diagnostics during invoke belong to
};

// what a query shows of one domain
struct domain_entry final {
    std::string name;
    std::string title;
    std::string uuid;
    std::string address; // empty without one
    domain_state state = domain_state::stopped;
    bool autostart = false;
};

// libvirt prints every error to stderr unless a handler is set. the handler lives in this module
// while libvirt stays loaded for good (it links with nodelete), and the last instance resets it
// before the plugin can be unloaded
std::mutex error_handler_mutex;
u32 error_handler_users = 0;

void quiet_error_handler(void *, virErrorPtr) {}

void error_handler_acquire() {
    const std::lock_guard<std::mutex> lock{error_handler_mutex};
    if (error_handler_users++ == 0) {
        virSetErrorFunc(nullptr, quiet_error_handler);
    }
}

void error_handler_release() {
    const std::lock_guard<std::mutex> lock{error_handler_mutex};
    if (--error_handler_users == 0) {
        virSetErrorFunc(nullptr, nullptr);
    }
}

// the calling thread's last libvirt error, reset after reading
std::string take_last_error(int *code = nullptr) {
    const virError *error = virGetLastError();
    std::string text = error != nullptr && error->message != nullptr ? error->message : "no libvirt error recorded";
    if (code != nullptr) {
        *code = error != nullptr ? error->code : VIR_ERR_OK;
    }
    virResetLastError();
    return text;
}

void log_line(const virsh_state &s, std::string_view line) {
    s.host->log(s.instance, str_from(line));
}

// reports message as a plugin diagnostic and logs it with cause
void fail(
    const virsh_state &s, u64 generation, std::string_view text, std::span<const kbl_arg> args,
    std::string_view cause) {
    const std::string message = str_translate(s.host, s.instance, text, args);
    s.host->diagnostic(s.instance, generation, str_from(message));
    log_line(s, message + ": " + std::string{cause});
}

// false with the reason
bool read_settings(const kbl_host *host, kbl_instance *instance, virsh_state *s, std::string *error) {
    kbl_str uri{};
    if (!host->setting(instance, str_from("uri"), 0, &uri)) {
        s->uri = DEFAULT_URI;
    } else if (uri.len == 0) {
        *error = "uri is empty";
        return false;
    } else {
        s->uri = str_view(uri);
    }

    u32 count = 0;
    if (!host->setting_count(instance, str_from("viewer"), &count)) {
        s->viewer.emplace_back(DEFAULT_VIEWER);
    } else {
        s->viewer = str_setting_list(host, instance, "viewer");
    }
    if (s->viewer.empty()) {
        *error = "viewer is an empty list";
        return false;
    }
    if (s->viewer[0].empty()) {
        *error = "viewer starts with an empty program";
        return false;
    }

    for (u32 i = 0; i < DOMAIN_STATE_COUNT; ++i) {
        const image_setting &setting = IMAGE_SETTINGS[i];
        domain_image &image = s->images[i];
        if (!str_setting_image(host, instance, setting.key, setting.default_name, &image.ref, &image.kind, error)) {
            return false;
        }
    }

    return true;
}

bool virsh_create(const kbl_host *host, kbl_instance *instance, void **state) {
    if (virInitialize() < 0) {
        host->log(instance, str_from("libvirt failed to initialize"));
        return false;
    }

    virsh_state *s = new (std::nothrow) virsh_state{};
    if (s == nullptr) {
        host->log(instance, str_from("out of memory"));
        return false;
    }
    s->host = host;
    s->instance = instance;

    std::string error;
    if (!read_settings(host, instance, s, &error)) {
        host->log(instance, str_from(error));
        delete s;
        return false;
    }

    error_handler_acquire();
    *state = s;
    return true;
}

void virsh_destroy(void *state) {
    delete static_cast<virsh_state *>(state);
    error_handler_release();
}

// a connection without interaction, null after reporting the failure for generation
virConnectPtr open_connection(const virsh_state &s, u64 generation) {
    virConnectPtr conn = virConnectOpenAuth(s.uri.c_str(), nullptr, 0);
    if (conn == nullptr) {
        const kbl_arg args[] = {{str_from("uri"), str_from(s.uri)}};
        fail(s, generation, "Cannot connect to libvirt at {uri}", args, take_last_error());
    }
    return conn;
}

domain_state state_of(bool active, int state) {
    if (!active) {
        return domain_state::stopped;
    }
    switch (state) {
        case VIR_DOMAIN_PAUSED:
            return domain_state::paused;
        case VIR_DOMAIN_PMSUSPENDED:
            return domain_state::suspended;
        case VIR_DOMAIN_CRASHED:
            return domain_state::crashed;
        default:
            return domain_state::running;
    }
}

// the first IPv4 address over the interfaces in definition order, otherwise the first IPv6
// address, from the DHCP leases of libvirt's own networks
std::string address_of(const virsh_state &s, virDomainPtr dom) {
    virDomainInterfacePtr *interfaces = nullptr;
    const int count = virDomainInterfaceAddresses(dom, &interfaces, VIR_DOMAIN_INTERFACE_ADDRESSES_SRC_LEASE, 0);
    if (count < 0) {
        log_line(s, "cannot read the addresses of " + std::string{virDomainGetName(dom)} + ": " + take_last_error());
        return {};
    }
    const auto guard = scope_guard{[interfaces, count] {
        for (int i = 0; i < count; ++i) {
            virDomainInterfaceFree(interfaces[i]);
        }
        std::free(interfaces);
    }};

    std::string ipv6;
    for (int i = 0; i < count; ++i) {
        const virDomainInterface &iface = *interfaces[i];
        for (unsigned int j = 0; j < iface.naddrs; ++j) {
            const virDomainIPAddress &address = iface.addrs[j];
            if (address.addr == nullptr || address.addr[0] == '\0') {
                continue;
            }
            if (address.type == VIR_IP_ADDR_TYPE_IPV4) {
                return address.addr;
            }
            if (address.type == VIR_IP_ADDR_TYPE_IPV6 && ipv6.empty()) {
                ipv6 = address.addr;
            }
        }
    }
    return ipv6;
}

std::string title_of(const virsh_state &s, virDomainPtr dom) {
    char *title = virDomainGetMetadata(dom, VIR_DOMAIN_METADATA_TITLE, nullptr, 0);
    if (title == nullptr) {
        int code = VIR_ERR_OK;
        const std::string cause = take_last_error(&code);
        if (code != VIR_ERR_NO_DOMAIN_METADATA) {
            log_line(s, "cannot read the title of " + std::string{virDomainGetName(dom)} + ": " + cause);
        }
        return {};
    }
    std::string out = title;
    std::free(title);
    return out;
}

// false after logging why the domain can't be shown, typically since it went away meanwhile
bool read_domain(const virsh_state &s, virDomainPtr dom, domain_entry *out) {
    const char *name = virDomainGetName(dom);
    char uuid[VIR_UUID_STRING_BUFLEN] = {};
    const int active = virDomainIsActive(dom);
    int state = VIR_DOMAIN_NOSTATE;
    int reason = 0;
    const bool read = name != nullptr &&
                      virDomainGetUUIDString(dom, uuid) == 0 &&
                      active >= 0 &&
                      (active == 0 || virDomainGetState(dom, &state, &reason, 0) == 0);
    if (!read) {
        log_line(s, "skipped domain " + std::string{name != nullptr ? name : "?"} + ": " + take_last_error());
        return false;
    }

    out->name = name;
    out->uuid = uuid;
    out->state = state_of(active != 0, state);

    out->title = title_of(s, dom);
    if (out->title.empty()) {
        out->title = out->name;
    }

    int autostart = 0;
    if (virDomainGetAutostart(dom, &autostart) < 0) {
        log_line(s, "cannot read the autostart flag of " + out->name + ": " + take_last_error());
        autostart = 0;
    }
    out->autostart = autostart != 0;

    if (active != 0) {
        out->address = address_of(s, dom);
    }
    return true;
}

// active first, each group bytewise by title, then by name
void sort_entries(std::vector<domain_entry> *entries) {
    std::sort(entries->begin(), entries->end(), [](const domain_entry &a, const domain_entry &b) {
        const bool a_active = a.state != domain_state::stopped;
        const bool b_active = b.state != domain_state::stopped;
        if (a_active != b_active) {
            return a_active;
        }
        return a.title != b.title ? a.title < b.title : a.name < b.name;
    });
}

// the translated texts every item shares
struct item_texts final {
    std::string states[DOMAIN_STATE_COUNT];
    std::string autostart;
    std::string open;
    std::string boot;
    std::string shutdown;
    std::string reboot;
    std::string copy_address;
    std::string copy_name;
    std::string copy_uuid;
    std::string force_off;
};

item_texts translate_texts(const virsh_state &s) {
    const auto tr = [&s](std::string_view text) {
        return str_translate(s.host, s.instance, text);
    };

    item_texts texts;
    for (u32 i = 0; i < DOMAIN_STATE_COUNT; ++i) {
        texts.states[i] = tr(IMAGE_SETTINGS[i].label);
    }

    texts.autostart = tr("autostart");
    texts.open = tr("Open in virt-viewer");
    texts.boot = tr("Boot");
    texts.shutdown = tr("Send shutdown request");
    texts.reboot = tr("Send reboot request");
    texts.copy_address = tr("Copy IP address");
    texts.copy_name = tr("Copy name");
    texts.copy_uuid = tr("Copy UUID");
    texts.force_off = tr("Force off");

    return texts;
}

std::string subtitle_of(const domain_entry &entry, const item_texts &texts) {
    std::string out = texts.states[static_cast<u32>(entry.state)];

    if (entry.autostart) {
        out.append(SEPARATOR).append(texts.autostart);
    }

    if (!entry.address.empty()) {
        out.append(SEPARATOR).append(entry.address);
    }

    return out;
}

void push_entries(const virsh_state &s, u64 generation, const std::vector<const domain_entry *> &entries) {
    const item_texts texts = translate_texts(s);
    const std::size_t viewer_len = s.viewer.size() + VIEWER_EXTRA_ARGS;

    // sized up front, items point into every one of these
    std::vector<std::string> subtitles(entries.size());
    std::vector<kbl_str> copy_args(entries.size() * 3);
    std::vector<kbl_str> viewer_args(entries.size() * viewer_len);
    std::vector<kbl_action> actions(entries.size() * MAX_DOMAIN_ACTIONS);
    std::vector<kbl_item> items(entries.size());

    for (std::size_t i = 0; i < entries.size(); ++i) {
        const domain_entry &entry = *entries[i];
        const domain_image &image = s.images[static_cast<u32>(entry.state)];
        const bool active = entry.state != domain_state::stopped;
        const bool running = entry.state == domain_state::running;
        subtitles[i] = subtitle_of(entry, texts);

        kbl_str *argv = &viewer_args[i * viewer_len];
        for (std::size_t j = 0; j < s.viewer.size(); ++j) {
            argv[j] = str_from(s.viewer[j]);
        }
        argv[s.viewer.size() + 0] = str_from("--connect");
        argv[s.viewer.size() + 1] = str_from(s.uri);
        argv[s.viewer.size() + 2] = str_from("--attach");
        argv[s.viewer.size() + 3] = str_from(entry.name);

        kbl_str *copies = &copy_args[i * 3];
        copies[0] = str_from(entry.address);
        copies[1] = str_from(entry.name);
        copies[2] = str_from(entry.uuid);

        kbl_action *item_actions = &actions[i * MAX_DOMAIN_ACTIONS];
        u32 count = 0;
        const auto add = [item_actions, &count](
                             const std::string &label, u32 kind, const kbl_str *args, u32 arg_count) {
            kbl_action &action = item_actions[count++];
            action.label = str_from(label);
            action.kind = kind;
            action.args = args;
            action.arg_count = arg_count;
        };

        add(texts.open, KBL_ACTION_SPAWN, argv, static_cast<u32>(viewer_len));

        if (!active) {
            add(texts.boot, KBL_ACTION_INVOKE, &BOOT_ID, 1);
        }

        // a paused, suspended or crashed guest can't act on a request
        if (running) {
            add(texts.shutdown, KBL_ACTION_INVOKE, &SHUTDOWN_ID, 1);
            add(texts.reboot, KBL_ACTION_INVOKE, &REBOOT_ID, 1);
        }

        if (active && !entry.address.empty()) {
            add(texts.copy_address, KBL_ACTION_COPY, &copies[0], 1);
        }

        add(texts.copy_name, KBL_ACTION_COPY, &copies[1], 1);
        add(texts.copy_uuid, KBL_ACTION_COPY, &copies[2], 1);

        if (active) {
            add(texts.force_off, KBL_ACTION_INVOKE, &FORCE_OFF_ID, 1);
        }

        kbl_item &item = items[i];
        item.key = str_from(entry.name);
        item.title = str_from(entry.title);
        item.subtitle = str_from(subtitles[i]);
        item.image = str_from(image.ref);
        item.image_kind = image.kind;
        item.actions = item_actions;
        item.action_count = count;
    }

    s.host->push_items(s.instance, generation, items.data(), static_cast<u32>(items.size()));
}

void virsh_query(void *state, u64 generation, const kbl_match *match) {
    virsh_state &s = *static_cast<virsh_state *>(state);
    s.generation = generation;
    s.host->set_layout(s.instance, generation, KBL_LAYOUT_LIST);

    const bool captured = match->capture_count > 1 && match->capture_set[1];
    const std::string_view filter = captured ? str_view(match->captures[1]) : std::string_view{};

    virConnectPtr conn = open_connection(s, generation);
    if (conn == nullptr) {
        return;
    }

    const auto conn_guard = scope_guard{[conn] {
        virConnectClose(conn);
    }};

    virDomainPtr *domains = nullptr;
    const int count = virConnectListAllDomains(conn, &domains, 0);

    if (count < 0) {
        const kbl_arg args[] = {{str_from("uri"), str_from(s.uri)}};
        fail(s, generation, "Cannot list the domains at {uri}", args, take_last_error());
        return;
    }

    const auto domains_guard = scope_guard{[domains, count] {
        for (int i = 0; i < count; ++i) {
            virDomainFree(domains[i]);
        }
        std::free(domains);
    }};

    std::vector<domain_entry> entries;
    entries.reserve(static_cast<std::size_t>(count));

    for (int i = 0; i < count; ++i) {
        // every domain costs several calls to the daemon
        if (s.host->is_canceled(s.instance, generation)) {
            return;
        }
        domain_entry entry;
        if (read_domain(s, domains[i], &entry)) {
            entries.push_back(std::move(entry));
        }
    }
    sort_entries(&entries);

    const u32 cap = s.host->item_cap(s.instance);
    std::vector<const domain_entry *> matched;

    for (const domain_entry &entry : entries) {
        if (matched.size() >= cap) {
            break;
        }
        const kbl_str fields[] = {str_from(entry.title), str_from(entry.name)};
        if (s.host->filter_match(str_from(filter), fields, 2)) {
            matched.push_back(&entry);
        }
    }

    if (!matched.empty()) {
        push_entries(s, generation, matched);
    }
}

struct domain_operation final {
    kbl_str id;
    int (*run)(virDomainPtr dom);
    std::string_view failure; // the diagnostic, with the domain name as {domain}
};

constexpr domain_operation OPERATIONS[] = {
    {BOOT_ID, virDomainCreate, "Cannot boot {domain}"},
    {SHUTDOWN_ID, virDomainShutdown, "Cannot send a shutdown request to {domain}"},
    {REBOOT_ID,
        +[](virDomainPtr dom) {
            return virDomainReboot(dom, 0);
        },
        "Cannot send a reboot request to {domain}"},
    {FORCE_OFF_ID, virDomainDestroy, "Cannot force off {domain}"},
};

u32 virsh_invoke(void *state, kbl_str action_id, kbl_str item_key) {
    const virsh_state &s = *static_cast<const virsh_state *>(state);

    const domain_operation *operation = nullptr;
    for (const domain_operation &candidate : OPERATIONS) {
        if (str_view(candidate.id) == str_view(action_id)) {
            operation = &candidate;
        }
    }

    if (operation == nullptr) {
        return KBL_INVOKE_HIDE;
    }

    virConnectPtr conn = open_connection(s, s.generation);
    if (conn == nullptr) {
        return KBL_INVOKE_KEEP_RESULTS;
    }

    const auto conn_guard = scope_guard{[conn] {
        virConnectClose(conn);
    }};

    const std::string name{str_view(item_key)};
    const kbl_arg args[] = {{str_from("domain"), str_from(name)}};
    const auto report = [&s, &args](std::string_view text) -> u32 {
        int code = VIR_ERR_OK;
        const std::string cause = take_last_error(&code);
        fail(s, s.generation, code == VIR_ERR_NO_DOMAIN ? "The domain {domain} no longer exists" : text, args, cause);
        return KBL_INVOKE_KEEP_RESULTS;
    };

    virDomainPtr dom = virDomainLookupByName(conn, name.c_str());

    if (dom == nullptr) {
        return report("Cannot find the domain {domain}");
    }

    const auto dom_guard = scope_guard{[dom] {
        virDomainFree(dom);
    }};

    if (operation->run(dom) < 0) {
        return report(operation->failure);
    }

    return KBL_INVOKE_KEEP_SHOWN;
}

constexpr kbl_plugin VIRSH_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("virsh");
    plugin.name = str_from("Virtual machines");
    plugin.description = str_from("List, boot and shut down libvirt domains and open them in a viewer");
    plugin.create = virsh_create;
    plugin.destroy = virsh_destroy;
    plugin.query = virsh_query;
    plugin.invoke = virsh_invoke;
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &VIRSH_PLUGIN;
}
