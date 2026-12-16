#include "plugins/totp/totp_otp.h"

#include "plugins/totp/totp_sha1.h"

#include <sodium.h>

namespace {

constexpr char STEAM_ALPHABET[] = "23456789BCDFGHJKMNPQRTVWXY";
constexpr u32 STEAM_ALPHABET_SIZE = sizeof(STEAM_ALPHABET) - 1;

// writes the MAC to mac, which holds at least crypto_auth_hmacsha512_BYTES. returns its length
std::size_t hmac(u8 algorithm, std::span<const u8> secret, const u8 message[8], u8 *mac) {
    switch (algorithm) {
        case TOTP_ALGORITHM_SHA256: {
            crypto_auth_hmacsha256_state state;
            crypto_auth_hmacsha256_init(&state, secret.data(), secret.size());
            crypto_auth_hmacsha256_update(&state, message, 8);
            crypto_auth_hmacsha256_final(&state, mac);
            sodium_memzero(&state, sizeof(state));
            return crypto_auth_hmacsha256_BYTES;
        }
        case TOTP_ALGORITHM_SHA512: {
            crypto_auth_hmacsha512_state state;
            crypto_auth_hmacsha512_init(&state, secret.data(), secret.size());
            crypto_auth_hmacsha512_update(&state, message, 8);
            crypto_auth_hmacsha512_final(&state, mac);
            sodium_memzero(&state, sizeof(state));
            return crypto_auth_hmacsha512_BYTES;
        }
        case TOTP_ALGORITHM_SHA1:
        default: // unreachable for a validated entry, SHA1 is the inert choice
            totp_hmac_sha1(secret, std::span<const u8>{message, 8}, mac);
            return TOTP_SHA1_SIZE;
    }
}

} // namespace

std::string_view totp_algorithm_name(u8 algorithm) {
    switch (algorithm) {
        case TOTP_ALGORITHM_SHA256:
            return "SHA256";
        case TOTP_ALGORITHM_SHA512:
            return "SHA512";
        case TOTP_ALGORITHM_SHA1:
        default:
            return "SHA1";
    }
}

bool totp_params_valid(const totp_params &params) {
    switch (params.format) {
        case TOTP_FORMAT_DECIMAL:
            return params.algorithm >= TOTP_ALGORITHM_SHA1 &&
                   params.algorithm <= TOTP_ALGORITHM_SHA512 &&
                   params.digits >= TOTP_MIN_DIGITS &&
                   params.digits <= TOTP_MAX_DIGITS &&
                   params.period >= 1 &&
                   params.period <= TOTP_MAX_PERIOD;
        case TOTP_FORMAT_STEAM:
            return params.algorithm == TOTP_ALGORITHM_SHA1 &&
                   params.digits == TOTP_STEAM_DIGITS &&
                   params.period == TOTP_STEAM_PERIOD;
        default:
            return false;
    }
}

u64 totp_counter(s64 unix_time, u32 period) {
    if (unix_time < 0 || period == 0) {
        return 0;
    }
    return static_cast<u64>(unix_time) / period;
}

u32 totp_truncated(u8 algorithm, std::span<const u8> secret, u64 counter) {
    u8 message[8];
    for (u32 i = 0; i < 8; ++i) {
        message[7 - i] = static_cast<u8>(counter >> (i * 8));
    }

    u8 mac[crypto_auth_hmacsha512_BYTES];
    const std::size_t len = hmac(algorithm, secret, message, mac);
    const u32 offset = mac[len - 1] & 0x0f;
    const u32 value = (static_cast<u32>(mac[offset]) & 0x7f) << 24 |
                      static_cast<u32>(mac[offset + 1]) << 16 |
                      static_cast<u32>(mac[offset + 2]) << 8 |
                      static_cast<u32>(mac[offset + 3]);

    sodium_memzero(mac, sizeof(mac));
    return value;
}

std::size_t totp_code(const totp_params &params, std::span<const u8> secret, u64 counter, char out[TOTP_MAX_CODE_LEN]) {
    u32 value = totp_truncated(params.algorithm, secret, counter);

    if (params.format == TOTP_FORMAT_STEAM) {
        // the least significant base-26 digit comes first
        for (u32 i = 0; i < TOTP_STEAM_DIGITS; ++i) {
            out[i] = STEAM_ALPHABET[value % STEAM_ALPHABET_SIZE];
            value /= STEAM_ALPHABET_SIZE;
        }
        return TOTP_STEAM_DIGITS;
    }

    // a 31-bit value has at most 10 decimal digits, the modulus of 10 digits keeps it whole
    const u32 digits = params.digits <= TOTP_MAX_DIGITS ? params.digits : TOTP_MAX_DIGITS;
    u64 rest = value;
    for (u32 i = digits; i > 0; --i) {
        out[i - 1] = static_cast<char>('0' + rest % 10);
        rest /= 10;
    }
    return digits;
}
