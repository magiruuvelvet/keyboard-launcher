#pragma once

#include "core/types.h"

#include <cstddef>
#include <span>
#include <string_view>

// RFC 4648 section 6, ASCII case-insensitive. spaces and '-' are ignored, trailing '=' padding is
// optional. false for any other character, non-zero trailing bits, an empty result or one beyond
// out. *len is the decoded length
bool totp_base32_decode(std::string_view text, std::span<u8> out, std::size_t *len);

// RFC 4648 section 4 under the same rules, ignoring only spaces
bool totp_base64_decode(std::string_view text, std::span<u8> out, std::size_t *len);
