#pragma once

#include "core/types.h"
#include "plugins/shared/plugin_file.h"
#include "plugins/totp/totp_db.h"

#include <catch2/catch_test_macros.hpp>

#include <span>
#include <string>
#include <string_view>
#include <vector>

// the lowest limits the format allows, which keep key derivation fast
inline totp_header test_totp_header() {
    totp_header header;
    REQUIRE(totp_db_new_header(TOTP_MIN_OPS_LIMIT, TOTP_MIN_MEM_LIMIT_KIB, &header) == totp_db_status::ok);
    return header;
}

// the bytes of text, such as an ASCII secret
inline std::span<const u8> test_totp_bytes(std::string_view text) {
    // reinterpreting char as the unsigned bytes it holds
    return std::span<const u8>{reinterpret_cast<const u8 *>(text.data()), text.size()};
}

inline totp_entry test_totp_entry(std::string_view label, std::string_view secret, totp_params params = {}) {
    totp_entry entry;
    entry.label = label;
    entry.params = params;
    entry.secret = test_totp_bytes(secret);
    return entry;
}

// writes entries to path under passphrase and the header's salt and limits
inline void test_totp_write(
    const std::string &path, std::string_view passphrase, const totp_header &header,
    std::span<const totp_entry> entries) {
    SecureBuffer key;
    REQUIRE(totp_db_derive_key(passphrase, header, &key) == totp_db_status::ok);
    std::vector<u8> file;
    std::string detail;
    REQUIRE(totp_db_encrypt(header, key, entries, &file, &detail) == totp_db_status::ok);
    std::string cause;
    REQUIRE(plugin_file_replace(path, file, &cause));
}
