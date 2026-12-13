#include "core/plugin_abi.h"
#include "core/str.h"
#include "core/types.h"

#include <chrono>
#include <cstddef>
#include <iterator>
#include <new>
#include <random>
#include <string>
#include <string_view>

namespace {

constexpr u32 UUID_BYTES = 16;

struct uuid_version final {
    u8 number;
    std::string_view argument;
    std::string_view title;
};

// suggestion order
constexpr uuid_version VERSIONS[] = {
    {7, "7", "UUIDv7"},
    {4, "4", "UUIDv4"},
};

struct uuid_state final {
    const kbl_host *host;
    kbl_instance *instance;
    std::random_device random;
};

u64 unix_ms_now() {
    // system_clock counts from the Unix epoch since C++20
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<u64>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

// RFC 9562, lowercase in the 8-4-4-4-12 form. version 4 is random apart from version and variant,
// version 7 replaces the first 48 bits with the big-endian Unix milliseconds
std::string uuid_text(u8 version, std::random_device &random) {
    u8 bytes[UUID_BYTES];
    for (u32 i = 0; i < UUID_BYTES; i += 4) {
        const u32 bits = random();
        for (u32 j = 0; j < 4; ++j) {
            bytes[i + j] = static_cast<u8>(bits >> (8 * j));
        }
    }
    if (version == 7) {
        const u64 unix_ms = unix_ms_now();
        for (u32 i = 0; i < 6; ++i) {
            bytes[i] = static_cast<u8>(unix_ms >> (40 - 8 * i));
        }
    }
    bytes[6] = static_cast<u8>((version << 4) | (bytes[6] & 0x0F));
    bytes[8] = static_cast<u8>(0x80 | (bytes[8] & 0x3F));

    constexpr char HEX[] = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    for (u32 i = 0; i < UUID_BYTES; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            out.push_back('-');
        }
        out.push_back(HEX[bytes[i] >> 4]);
        out.push_back(HEX[bytes[i] & 0x0F]);
    }
    return out;
}

void push_uuid(uuid_state &s, u64 generation, const kbl_match &match, const uuid_version &version) {
    const std::string uuid = uuid_text(version.number, s.random);
    const std::string label = str_translate(s.host, s.instance, "Copy");

    const kbl_str payload = str_from(uuid);
    kbl_action action{};
    action.label = str_from(label);
    action.kind = KBL_ACTION_COPY;
    action.args = &payload;
    action.arg_count = 1;

    kbl_item item{};
    item.key = str_from("uuid");
    item.title = str_from(uuid);
    // Tab on the unchanged query starts a new generation and with it a new UUID
    item.completion = match.query;
    item.actions = &action;
    item.action_count = 1;
    s.host->push_items(s.instance, generation, &item, 1);
}

void push_suggestions(const uuid_state &s, u64 generation, const kbl_match &match) {
    const std::string_view base = str_trim(str_view(match.query));
    std::string completions[std::size(VERSIONS)];
    kbl_item items[std::size(VERSIONS)] = {};
    for (std::size_t i = 0; i < std::size(VERSIONS); ++i) {
        completions[i].append(base).append(" ").append(VERSIONS[i].argument);
        items[i].key = str_from(VERSIONS[i].argument);
        items[i].title = str_from(VERSIONS[i].title);
        items[i].completion = str_from(completions[i]);
    }
    s.host->push_items(s.instance, generation, items, static_cast<u32>(std::size(VERSIONS)));
}

bool uuid_create(const kbl_host *host, kbl_instance *instance, void **state) {
    *state = new (std::nothrow) uuid_state{host, instance, {}};
    if (*state == nullptr) {
        host->log(instance, str_from("out of memory"));
        return false;
    }
    return true;
}

void uuid_destroy(void *state) {
    delete static_cast<uuid_state *>(state);
}

void uuid_query(void *state, u64 generation, const kbl_match *match) {
    uuid_state &s = *static_cast<uuid_state *>(state);
    const bool captured = match->capture_count > 1 && match->capture_set[1];
    const std::string_view argument = captured ? str_trim(str_view(match->captures[1])) : std::string_view{};
    if (argument.empty()) {
        push_suggestions(s, generation, *match);
        return;
    }
    for (const uuid_version &version : VERSIONS) {
        if (argument == version.argument) {
            push_uuid(s, generation, *match, version);
            return;
        }
    }
}

u32 uuid_invoke(void *, kbl_str, kbl_str) {
    return KBL_INVOKE_HIDE;
}

constexpr kbl_plugin UUID_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("uuid");
    plugin.name = str_from("UUID");
    plugin.description = str_from("Generate a random UUIDv7 or UUIDv4");
    plugin.create = uuid_create;
    plugin.destroy = uuid_destroy;
    plugin.query = uuid_query;
    plugin.invoke = uuid_invoke;
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &UUID_PLUGIN;
}
