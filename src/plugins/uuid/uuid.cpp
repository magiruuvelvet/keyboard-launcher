#include "core/plugin_abi.h"
#include "core/str.h"
#include "core/types.h"

#include <chrono>
#include <new>
#include <random>
#include <string>

namespace {

constexpr u32 UUID_BYTES = 16;

struct uuid_state final {
    const kbl_host *host;
    kbl_instance *instance;
    std::random_device random;
};

// RFC 9562 version 7: 48-bit big-endian Unix milliseconds, version, 12 random bits, variant, 62
// random bits. lowercase in the 8-4-4-4-12 form
std::string uuid_v7_text(u64 unix_ms, std::random_device &random) {
    u8 bytes[UUID_BYTES];
    for (u32 i = 0; i < 6; ++i) {
        bytes[i] = static_cast<u8>(unix_ms >> (40 - 8 * i));
    }
    for (u32 i = 6; i < UUID_BYTES; i += 2) {
        const u32 bits = random();
        bytes[i] = static_cast<u8>(bits);
        bytes[i + 1] = static_cast<u8>(bits >> 8);
    }
    bytes[6] = static_cast<u8>(0x70 | (bytes[6] & 0x0F));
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
    // system_clock counts from the Unix epoch since C++20
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const u64 unix_ms = static_cast<u64>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
    const std::string uuid = uuid_v7_text(unix_ms, s.random);
    const std::string label = str_translate(s.host, s.instance, "Copy");
    const std::string completion = str_toggle_trailing_space(str_view(match->query));

    const kbl_str payload = str_from(uuid);
    kbl_action action{};
    action.label = str_from(label);
    action.kind = KBL_ACTION_COPY;
    action.args = &payload;
    action.arg_count = 1;

    kbl_item item{};
    item.key = str_from("uuid");
    item.title = str_from(uuid);
    item.completion = str_from(completion);
    item.actions = &action;
    item.action_count = 1;
    s.host->push_items(s.instance, generation, &item, 1);
}

u32 uuid_invoke(void *, kbl_str, kbl_str) {
    return KBL_INVOKE_HIDE;
}

constexpr kbl_plugin UUID_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("uuid");
    plugin.name = str_from("UUID");
    plugin.description = str_from("Generate a random UUIDv7");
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
