#pragma once

#include "core/types.h"
#include "plugins/totp/totp_otp.h"

#include <cstddef>
#include <span>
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
