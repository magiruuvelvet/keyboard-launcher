#pragma once

#include "core/types.h"

#include <cstddef>
#include <span>
#include <string_view>

// numbering of the database file's format and algorithm fields
enum {
    TOTP_FORMAT_DECIMAL = 1,
    TOTP_FORMAT_STEAM = 2,
};

enum {
    TOTP_ALGORITHM_SHA1 = 1,
    TOTP_ALGORITHM_SHA256 = 2,
    TOTP_ALGORITHM_SHA512 = 3,
};

constexpr u8 TOTP_MIN_DIGITS = 6;
constexpr u8 TOTP_MAX_DIGITS = 10;
constexpr u8 TOTP_STEAM_DIGITS = 5;
constexpr u32 TOTP_MAX_PERIOD = 86400;
constexpr u32 TOTP_STEAM_PERIOD = 30;
constexpr u8 TOTP_DEFAULT_DIGITS = 6;
constexpr u32 TOTP_DEFAULT_PERIOD = 30;
constexpr std::size_t TOTP_MAX_SECRET = 1024;
constexpr std::size_t TOTP_MAX_CODE_LEN = TOTP_MAX_DIGITS;

struct totp_params final {
    u8 format = TOTP_FORMAT_DECIMAL;
    u8 algorithm = TOTP_ALGORITHM_SHA1;
    u8 digits = TOTP_DEFAULT_DIGITS;
    u32 period = TOTP_DEFAULT_PERIOD;
};

// SHA1, SHA256 or SHA512, SHA1 for an unknown number
std::string_view totp_algorithm_name(u8 algorithm);

// true when the combination is one an entry may hold
bool totp_params_valid(const totp_params &params);

// floor(unix_time / period), 0 before the epoch
u64 totp_counter(s64 unix_time, u32 period);

// the 31-bit value of RFC 4226's dynamic truncation over the HMAC of counter
u32 totp_truncated(u8 algorithm, std::span<const u8> secret, u64 counter);

// the code of counter for valid params, written to out without a NUL. returns its length
std::size_t totp_code(const totp_params &params, std::span<const u8> secret, u64 counter, char out[TOTP_MAX_CODE_LEN]);
