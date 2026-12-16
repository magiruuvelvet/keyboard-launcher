#pragma once

#include "core/types.h"
#include "plugins/totp/totp_otp.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

constexpr std::size_t TOTP_HEADER_SIZE = 60;
constexpr std::size_t TOTP_SALT_SIZE = 16;
constexpr std::size_t TOTP_NONCE_SIZE = 24;
constexpr std::size_t TOTP_KEY_SIZE = 32;
constexpr std::size_t TOTP_TAG_SIZE = 16;
constexpr std::size_t TOTP_PAYLOAD_BLOCK = 1024;
constexpr std::size_t TOTP_MAX_TEXT_IMAGE = 64;

constexpr u32 TOTP_MIN_OPS_LIMIT = 1;
constexpr u32 TOTP_MAX_OPS_LIMIT = 16;
constexpr u32 TOTP_MIN_MEM_LIMIT_KIB = 8192;
constexpr u32 TOTP_MAX_MEM_LIMIT_KIB = 1048576;
constexpr u32 TOTP_DEFAULT_OPS_LIMIT = 3;
constexpr u32 TOTP_DEFAULT_MEM_LIMIT_KIB = 262144;

// numbering of an entry's image kind field
enum {
    TOTP_IMAGE_NONE = 0,
    TOTP_IMAGE_FILE = 1,
    TOTP_IMAGE_ICON = 2,
    TOTP_IMAGE_TEXT = 3,
};

// libsodium's guarded allocation, locked against swapping where the system allows it and wiped
// when released. moves hand over the allocation
class SecureBuffer final {
    u8 *bytes = nullptr;
    std::size_t len = 0;

public:
    SecureBuffer() = default;
    ~SecureBuffer();

    // replaces any previous allocation. false when the allocation fails, which leaves none
    bool allocate(std::size_t size);
    void release();

    u8 *data() {
        return this->bytes;
    }

    const u8 *data() const {
        return this->bytes;
    }

    std::size_t size() const {
        return this->len;
    }

    std::span<const u8> view() const {
        return std::span<const u8>{this->bytes, this->len};
    }

    SecureBuffer(SecureBuffer &&other) noexcept;
    SecureBuffer &operator=(SecureBuffer &&other) noexcept;
    SecureBuffer(const SecureBuffer &) = delete;
    SecureBuffer &operator=(const SecureBuffer &) = delete;
};

// the format version every write produces. version 1 files are read, entries then have no flags
constexpr u16 TOTP_FORMAT_VERSION = 2;

// an entry kept in the database although no longer in use
constexpr u32 TOTP_FLAG_OBSOLETE = 1u << 0;

// the entry flag bits this build knows. any other bit refuses the entry, since a rewrite would
// otherwise drop it unnoticed
constexpr u32 TOTP_KNOWN_FLAGS = TOTP_FLAG_OBSOLETE;

// the header fields that vary. the KDF id and AEAD id are fixed once parsed
struct totp_header final {
    u16 version = TOTP_FORMAT_VERSION; // as read, writes ignore it
    u32 ops_limit = TOTP_DEFAULT_OPS_LIMIT;
    u32 mem_limit_kib = TOTP_DEFAULT_MEM_LIMIT_KIB;
    u8 salt[TOTP_SALT_SIZE] = {};
    u8 nonce[TOTP_NONCE_SIZE] = {};
};

// the strings and the secret point into memory the entry doesn't own
struct totp_entry final {
    std::string_view label;
    u8 image_kind = TOTP_IMAGE_NONE;
    std::string_view image;
    totp_params params;
    std::span<const u8> secret;
    u32 flags = 0;
};

// a decrypted database. entries point into payload and are ordered bytewise by label
struct totp_db final {
    totp_header header;
    SecureBuffer payload;
    std::vector<totp_entry> entries;
};

enum class totp_db_status {
    ok,
    out_of_memory,
    crypto_unavailable,
    read_failed,
    write_failed,
    not_a_database,
    damaged,
    unknown_version,
    unknown_kdf,
    unknown_aead,
    ops_limit_range,
    mem_limit_range,
    decrypt_failed,
    invalid_entry,
};

// a source-language sentence for a status other than ok, with a {path} placeholder where the
// database's path belongs
std::string_view totp_db_status_text(totp_db_status status);

// true for a relative path of non-empty components joined by single '/', none of them "." or ".."
bool totp_path_normal(std::string_view path);

// false with the violated rule of an entry on its own, uniqueness aside
bool totp_entry_valid(const totp_entry &entry, std::string *detail);

totp_db_status totp_db_parse_header(std::span<const u8> file, totp_header *out);

// true when both headers derive the same key from the same passphrase
bool totp_db_same_kdf(const totp_header &a, const totp_header &b);

// limits within their ranges and a fresh random salt
totp_db_status totp_db_new_header(u32 ops_limit, u32 mem_limit_kib, totp_header *out);

// the Argon2id key of passphrase under the header's salt and limits
totp_db_status totp_db_derive_key(std::string_view passphrase, const totp_header &header, SecureBuffer *key);

// decrypts and validates a whole file whose header parsed into header. detail states the damage or
// the violated rule
totp_db_status totp_db_decrypt(
    std::span<const u8> file, const totp_header &header, const SecureBuffer &key, totp_db *out, std::string *detail);

// the file bytes of entries under the header's salt and limits with a fresh nonce
totp_db_status totp_db_encrypt(
    const totp_header &header, const SecureBuffer &key, std::span<const totp_entry> entries, std::vector<u8> *file,
    std::string *detail);
