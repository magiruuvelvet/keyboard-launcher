#include "plugins/totp/totp_secret.h"

#include <sodium.h>

namespace {

// text without its trailing run of padding and ignored characters
std::string_view trim_padding(std::string_view text, std::string_view ignored) {
    while (!text.empty() && (text.back() == '=' || ignored.find(text.back()) != std::string_view::npos)) {
        text.remove_suffix(1);
    }
    return text;
}

// the 5-bit value of a Base32 character, -1 for any other
s32 base32_value(char c) {
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a';
    }
    if (c >= '2' && c <= '7') {
        return c - '2' + 26;
    }
    return -1;
}

} // namespace

bool totp_base32_decode(std::string_view text, std::span<u8> out, std::size_t *len) {
    constexpr std::string_view IGNORED = " -";
    const std::string_view body = trim_padding(text, IGNORED);

    u32 acc = 0;
    u32 bits = 0;
    std::size_t written = 0;
    bool valid = true;

    for (const char c : body) {
        if (IGNORED.find(c) != std::string_view::npos) {
            continue;
        }

        const s32 value = base32_value(c);
        if (value < 0) {
            valid = false;
            break;
        }

        acc = (acc << 5 | static_cast<u32>(value)) & 0x1fff;
        bits += 5;

        if (bits >= 8) {
            bits -= 8;

            if (written >= out.size()) {
                valid = false;
                break;
            }

            out[written++] = static_cast<u8>(acc >> bits);
        }
    }

    // a whole unused character, or set bits in the last one, is no encoder's output
    valid = valid && bits < 5 && (acc & ((1u << bits) - 1)) == 0 && written > 0;
    acc = 0;

    if (!valid) {
        sodium_memzero(out.data(), written);
        return false;
    }

    *len = written;
    return true;
}

void totp_base32_encode(std::span<const u8> bytes, char *out) {
    constexpr char ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    u32 acc = 0;
    u32 bits = 0;
    std::size_t written = 0;

    for (const u8 byte : bytes) {
        acc = (acc << 8 | byte) & 0xfff;
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            out[written++] = ALPHABET[(acc >> bits) & 0x1f];
        }
    }

    if (bits > 0) {
        out[written] = ALPHABET[(acc << (5 - bits)) & 0x1f];
    }

    acc = 0;
}

bool totp_base64_decode(std::string_view text, std::span<u8> out, std::size_t *len) {
    const std::string_view body = trim_padding(text, " ");
    std::size_t written = 0;

    // a null end pointer makes any character outside the alphabet and " " an error
    const int status = sodium_base642bin(
        out.data(), out.size(), body.data(), body.size(), " ", &written, nullptr,
        sodium_base64_VARIANT_ORIGINAL_NO_PADDING);

    if (status != 0 || written == 0) {
        sodium_memzero(out.data(), out.size());
        return false;
    }

    *len = written;
    return true;
}
