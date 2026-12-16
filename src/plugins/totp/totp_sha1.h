#pragma once

#include "core/types.h"

#include <cstddef>
#include <span>

constexpr std::size_t TOTP_SHA1_SIZE = 20;

// libsodium has no SHA-1, which HMAC-SHA1 based TOTP still needs.
// every intermediate state is wiped before returning, the key is secret.
void totp_sha1(std::span<const u8> data, u8 out[TOTP_SHA1_SIZE]);
void totp_hmac_sha1(std::span<const u8> key, std::span<const u8> message, u8 out[TOTP_SHA1_SIZE]);
