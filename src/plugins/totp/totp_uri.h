#pragma once

#include "core/types.h"
#include "plugins/totp/totp_otp.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

enum class totp_uri_status {
    ok,
    unknown_scheme,
    unsupported_type,
    malformed,
    repeated_parameter,
    bad_escape,
    missing_secret,
    invalid_secret,
    unknown_encoder,
    invalid_algorithm,
    invalid_digits,
    invalid_period,
};

// reads an otpauth URI of type totp or steam. force_steam reads a totp URI as Steam without an
// encoder marker. the decoded secret goes to secret, which holds TOTP_MAX_SECRET bytes for every
// valid one. params and secret_len are set only on ok
totp_uri_status totp_uri_parse(
    std::string_view uri, bool force_steam, totp_params *params, std::span<u8> secret, std::size_t *secret_len);

// a sentence stating why the URI was refused
std::string_view totp_uri_status_text(totp_uri_status status);

// a decimal number of at most 10 digits from 1 to max, as digits and period take it
bool totp_uri_number(std::string_view text, u32 max, u32 *out);

// SHA1, SHA256 or SHA512, ASCII case-insensitive
bool totp_uri_algorithm(std::string_view text, u8 *out);

// an otpauth URI of type totp with label percent-encoded as the URI label, the secret in unpadded
// Base32, algorithm, digits and period, and encoder=steam for the Steam format. it holds the
// secret, which the caller wipes
std::string totp_uri_format(std::string_view label, const totp_params &params, std::span<const u8> secret);
