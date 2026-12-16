#include "plugins/totp/totp_db.h"

#include "core/utf8.h"

#include <sodium.h>

#include <algorithm>
#include <cstring>
#include <utility>

namespace {

constexpr u8 MAGIC[8] = {'K', 'L', 'T', 'O', 'T', 'P', 0, 0};
constexpr u16 FORMAT_VERSION_NO_FLAGS = 1;
constexpr u8 KDF_ARGON2ID13 = 1;
constexpr u8 AEAD_XCHACHA20POLY1305 = 1;
constexpr std::size_t MAX_U16 = 65535;

static_assert(TOTP_KEY_SIZE == crypto_aead_xchacha20poly1305_ietf_KEYBYTES);
static_assert(TOTP_NONCE_SIZE == crypto_aead_xchacha20poly1305_ietf_NPUBBYTES);
static_assert(TOTP_TAG_SIZE == crypto_aead_xchacha20poly1305_ietf_ABYTES);
static_assert(TOTP_SALT_SIZE == crypto_pwhash_argon2id_SALTBYTES);

u16 read_u16(const u8 *p) {
    return static_cast<u16>(p[0] | p[1] << 8);
}

u32 read_u32(const u8 *p) {
    return static_cast<u32>(p[0]) |
           static_cast<u32>(p[1]) << 8 |
           static_cast<u32>(p[2]) << 16 |
           static_cast<u32>(p[3]) << 24;
}

void write_u16(u8 *p, u16 value) {
    p[0] = static_cast<u8>(value);
    p[1] = static_cast<u8>(value >> 8);
}

void write_u32(u8 *p, u32 value) {
    for (u32 i = 0; i < 4; ++i) {
        p[i] = static_cast<u8>(value >> (i * 8));
    }
}

// C0 controls, DEL and the C1 controls U+0080 to U+009F, whose UTF-8 form is C2 80 to C2 9F
bool has_control(std::string_view text) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        const u8 byte = static_cast<u8>(text[i]);

        if (byte < 0x20 || byte == 0x7f) {
            return true;
        }

        if (byte == 0xc2 && i + 1 < text.size() && static_cast<u8>(text[i + 1]) <= 0x9f) {
            return true;
        }
    }

    return false;
}

void write_header_bytes(const totp_header &header, u8 out[TOTP_HEADER_SIZE]) {
    std::memcpy(out, MAGIC, sizeof(MAGIC));
    write_u16(out + 8, TOTP_FORMAT_VERSION);
    out[10] = KDF_ARGON2ID13;
    out[11] = AEAD_XCHACHA20POLY1305;
    write_u32(out + 12, header.ops_limit);
    write_u32(out + 16, header.mem_limit_kib);
    std::memcpy(out + 20, header.salt, TOTP_SALT_SIZE);
    std::memcpy(out + 36, header.nonce, TOTP_NONCE_SIZE);
}

bool limits_valid(u32 ops_limit, u32 mem_limit_kib, totp_db_status *status) {
    if (ops_limit < TOTP_MIN_OPS_LIMIT || ops_limit > TOTP_MAX_OPS_LIMIT) {
        *status = totp_db_status::ops_limit_range;
        return false;
    }

    if (mem_limit_kib < TOTP_MIN_MEM_LIMIT_KIB || mem_limit_kib > TOTP_MAX_MEM_LIMIT_KIB) {
        *status = totp_db_status::mem_limit_range;
        return false;
    }

    return true;
}

bool crypto_ready() {
    return sodium_init() >= 0;
}

// a bounds-checked reader over the decrypted payload
struct payload_reader final {
    const u8 *data;
    std::size_t size;
    std::size_t pos = 0;

    bool take(std::size_t n, const u8 **out) {
        if (n > this->size - this->pos) {
            return false;
        }
        *out = this->data + this->pos;
        this->pos += n;
        return true;
    }

    bool u8_field(u8 *out) {
        const u8 *p = nullptr;
        if (!this->take(1, &p)) {
            return false;
        }
        *out = p[0];
        return true;
    }

    bool u32_field(u32 *out) {
        const u8 *p = nullptr;
        if (!this->take(4, &p)) {
            return false;
        }
        *out = read_u32(p);
        return true;
    }

    // a u16 length followed by that many bytes
    bool bytes_field(std::span<const u8> *out) {
        const u8 *p = nullptr;
        if (!this->take(2, &p)) {
            return false;
        }
        const u16 len = read_u16(p);
        if (!this->take(len, &p)) {
            return false;
        }
        *out = std::span<const u8>{p, len};
        return true;
    }

    bool text_field(std::string_view *out) {
        std::span<const u8> bytes;
        if (!this->bytes_field(&bytes)) {
            return false;
        }
        // the payload's bytes viewed as the UTF-8 text they encode
        *out = std::string_view{reinterpret_cast<const char *>(bytes.data()), bytes.size()};
        return true;
    }
};

bool read_entry(payload_reader *r, u16 version, totp_entry *out) {
    std::span<const u8> secret;
    const bool complete = r->text_field(&out->label) &&
                          r->u8_field(&out->image_kind) &&
                          r->text_field(&out->image) &&
                          r->u8_field(&out->params.format) &&
                          r->u8_field(&out->params.algorithm) &&
                          r->u8_field(&out->params.digits) &&
                          r->u32_field(&out->params.period) &&
                          r->bytes_field(&secret) &&
                          (version == FORMAT_VERSION_NO_FLAGS || r->u32_field(&out->flags));
    out->secret = secret;
    return complete;
}

// the entries of a decrypted payload, damaged with detail when its structure is broken
totp_db_status parse_payload(
    std::span<const u8> payload, u16 version, std::vector<totp_entry> *entries, std::string *detail) {
    payload_reader r{payload.data(), payload.size()};
    u32 count = 0;
    if (!r.u32_field(&count)) {
        *detail = "the payload has no entry count";
        return totp_db_status::damaged;
    }

    entries->clear();
    for (u32 i = 0; i < count; ++i) {
        totp_entry entry;
        if (!read_entry(&r, version, &entry)) {
            *detail = "the entry count exceeds the payload";
            return totp_db_status::damaged;
        }
        entries->push_back(entry);
    }

    const std::size_t padded = (r.pos + TOTP_PAYLOAD_BLOCK - 1) / TOTP_PAYLOAD_BLOCK * TOTP_PAYLOAD_BLOCK;
    if (payload.size() != padded) {
        *detail = "the payload is not padded to the next multiple of 1024 bytes";
        return totp_db_status::damaged;
    }

    for (std::size_t i = r.pos; i < payload.size(); ++i) {
        if (payload[i] != 0) {
            *detail = "the payload's padding is not zero";
            return totp_db_status::damaged;
        }
    }

    for (u32 i = 0; i < count; ++i) {
        if (!totp_entry_valid((*entries)[i], detail)) {
            detail->insert(0, "entry " + std::to_string(i + 1) + ": ");
            return totp_db_status::invalid_entry;
        }
    }

    std::sort(entries->begin(), entries->end(), [](const totp_entry &a, const totp_entry &b) {
        return a.label < b.label;
    });

    for (std::size_t i = 1; i < entries->size(); ++i) {
        if ((*entries)[i - 1].label == (*entries)[i].label) {
            *detail = "two entries share a label";
            return totp_db_status::invalid_entry;
        }
    }

    return totp_db_status::ok;
}

std::size_t entry_size(const totp_entry &entry) {
    return 2 + entry.label.size() + 1 + 2 + entry.image.size() + 1 + 1 + 1 + 4 + 2 + entry.secret.size() + 4;
}

u8 *write_entry(u8 *p, const totp_entry &entry) {
    write_u16(p, static_cast<u16>(entry.label.size()));
    std::memcpy(p + 2, entry.label.data(), entry.label.size());
    p += 2 + entry.label.size();
    *p++ = entry.image_kind;
    write_u16(p, static_cast<u16>(entry.image.size()));

    if (!entry.image.empty()) {
        std::memcpy(p + 2, entry.image.data(), entry.image.size());
    }

    p += 2 + entry.image.size();
    *p++ = entry.params.format;
    *p++ = entry.params.algorithm;
    *p++ = entry.params.digits;
    write_u32(p, entry.params.period);
    p += 4;
    write_u16(p, static_cast<u16>(entry.secret.size()));
    std::memcpy(p + 2, entry.secret.data(), entry.secret.size());
    p += 2 + entry.secret.size();
    write_u32(p, entry.flags);
    return p + 4;
}

} // namespace

SecureBuffer::~SecureBuffer() {
    this->release();
}

bool SecureBuffer::allocate(std::size_t size) {
    this->release();
    if (!crypto_ready()) {
        return false;
    }

    // sodium_malloc refuses 0, a buffer always holds at least one byte
    this->bytes = static_cast<u8 *>(sodium_malloc(size > 0 ? size : 1));
    if (this->bytes == nullptr) {
        return false;
    }

    this->len = size;
    return true;
}

void SecureBuffer::release() {
    sodium_free(this->bytes); // wipes, null is ignored
    this->bytes = nullptr;
    this->len = 0;
}

SecureBuffer::SecureBuffer(SecureBuffer &&other) noexcept
    : bytes(std::exchange(other.bytes, nullptr)),
      len(std::exchange(other.len, 0)) {}

SecureBuffer &SecureBuffer::operator=(SecureBuffer &&other) noexcept {
    if (this != &other) {
        this->release();
        this->bytes = std::exchange(other.bytes, nullptr);
        this->len = std::exchange(other.len, 0);
    }
    return *this;
}

std::string_view totp_db_status_text(totp_db_status status) {
    switch (status) {
        case totp_db_status::ok:
            return "The database {path} is valid";
        case totp_db_status::out_of_memory:
            return "Out of memory while reading the database {path}";
        case totp_db_status::crypto_unavailable:
            return "The cryptography library failed to start";
        case totp_db_status::read_failed:
            return "Cannot read the database {path}";
        case totp_db_status::write_failed:
            return "Cannot write the database {path}";
        case totp_db_status::not_a_database:
            return "{path} is not a TOTP database";
        case totp_db_status::damaged:
            return "The database {path} is damaged";
        case totp_db_status::unknown_version:
            return "The database {path} has an unknown format version";
        case totp_db_status::unknown_kdf:
            return "The database {path} has an unknown key derivation id";
        case totp_db_status::unknown_aead:
            return "The database {path} has an unknown encryption id";
        case totp_db_status::ops_limit_range:
            return "The database {path} has an Argon2 operations limit outside 1 to 16";
        case totp_db_status::mem_limit_range:
            return "The database {path} has an Argon2 memory limit outside 8192 to 1048576 KiB";
        case totp_db_status::decrypt_failed:
            return "Wrong passphrase or damaged database";
        case totp_db_status::invalid_entry:
            return "The database {path} holds an invalid entry";
        default:
            return "The database {path} is refused";
    }
}

bool totp_path_normal(std::string_view path) {
    if (path.empty()) {
        return false;
    }
    std::size_t start = 0;
    for (;;) {
        const std::size_t slash = path.find('/', start);
        const std::string_view part = path.substr(start, slash == std::string_view::npos ? path.npos : slash - start);

        if (part.empty() || part == "." || part == "..") {
            return false;
        }

        if (slash == std::string_view::npos) {
            return true;
        }

        start = slash + 1;
    }
}

bool totp_entry_valid(const totp_entry &entry, std::string *detail) {
    if (entry.label.empty() || entry.label.size() > MAX_U16) {
        *detail = "the label is empty or longer than 65535 bytes";
        return false;
    }

    if (!utf8_valid(entry.label) || has_control(entry.label)) {
        *detail = "the label is not valid UTF-8 without control characters";
        return false;
    }

    if (entry.image_kind > TOTP_IMAGE_TEXT) {
        *detail = "the image kind is unknown";
        return false;
    }
    if ((entry.image_kind == TOTP_IMAGE_NONE) != entry.image.empty()) {
        *detail = "the image is empty for a kind other than none, or set for none";
        return false;
    }

    if (entry.image.size() > MAX_U16 || !utf8_valid(entry.image)) {
        *detail = "the image is not valid UTF-8 of at most 65535 bytes";
        return false;
    }

    if (entry.image_kind == TOTP_IMAGE_TEXT && entry.image.size() > TOTP_MAX_TEXT_IMAGE) {
        *detail = "the text image is longer than 64 bytes";
        return false;
    }

    if (entry.image_kind == TOTP_IMAGE_FILE && !totp_path_normal(entry.image)) {
        *detail = "the file image is not a relative path in normal form";
        return false;
    }

    if (!totp_params_valid(entry.params)) {
        *detail = "the format, algorithm, digit count or period is invalid";
        return false;
    }

    if (entry.secret.empty() || entry.secret.size() > TOTP_MAX_SECRET) {
        *detail = "the secret is not 1 to 1024 bytes long";
        return false;
    }

    if ((entry.flags & ~TOTP_KNOWN_FLAGS) != 0) {
        *detail = "the flags hold an unknown bit";
        return false;
    }

    return true;
}

totp_db_status totp_db_parse_header(std::span<const u8> file, totp_header *out) {
    if (file.size() < sizeof(MAGIC) || std::memcmp(file.data(), MAGIC, sizeof(MAGIC)) != 0) {
        return totp_db_status::not_a_database;
    }

    if (file.size() < TOTP_HEADER_SIZE + TOTP_TAG_SIZE) {
        return totp_db_status::damaged;
    }

    const u8 *p = file.data();
    const u16 version = read_u16(p + 8);
    if (version != FORMAT_VERSION_NO_FLAGS && version != TOTP_FORMAT_VERSION) {
        return totp_db_status::unknown_version;
    }

    if (p[10] != KDF_ARGON2ID13) {
        return totp_db_status::unknown_kdf;
    }

    if (p[11] != AEAD_XCHACHA20POLY1305) {
        return totp_db_status::unknown_aead;
    }

    totp_header header;
    header.version = version;
    header.ops_limit = read_u32(p + 12);
    header.mem_limit_kib = read_u32(p + 16);
    totp_db_status status = totp_db_status::ok;

    if (!limits_valid(header.ops_limit, header.mem_limit_kib, &status)) {
        return status;
    }

    std::memcpy(header.salt, p + 20, TOTP_SALT_SIZE);
    std::memcpy(header.nonce, p + 36, TOTP_NONCE_SIZE);
    *out = header;
    return totp_db_status::ok;
}

bool totp_db_same_kdf(const totp_header &a, const totp_header &b) {
    return a.ops_limit == b.ops_limit &&
           a.mem_limit_kib == b.mem_limit_kib &&
           std::memcmp(a.salt, b.salt, TOTP_SALT_SIZE) == 0;
}

totp_db_status totp_db_new_header(u32 ops_limit, u32 mem_limit_kib, totp_header *out) {
    totp_db_status status = totp_db_status::ok;

    if (!limits_valid(ops_limit, mem_limit_kib, &status)) {
        return status;
    }

    if (!crypto_ready()) {
        return totp_db_status::crypto_unavailable;
    }

    totp_header header;
    header.ops_limit = ops_limit;
    header.mem_limit_kib = mem_limit_kib;
    randombytes_buf(header.salt, TOTP_SALT_SIZE);
    *out = header;

    return totp_db_status::ok;
}

totp_db_status totp_db_derive_key(std::string_view passphrase, const totp_header &header, SecureBuffer *key) {
    if (!key->allocate(TOTP_KEY_SIZE)) {
        return crypto_ready() ? totp_db_status::out_of_memory : totp_db_status::crypto_unavailable;
    }

    const int result = crypto_pwhash(
        key->data(), TOTP_KEY_SIZE, passphrase.data(), passphrase.size(), header.salt, header.ops_limit,
        static_cast<std::size_t>(header.mem_limit_kib) * 1024, crypto_pwhash_ALG_ARGON2ID13);

    if (result != 0) {
        key->release();
        return totp_db_status::out_of_memory; // the only failure for limits within their ranges
    }

    return totp_db_status::ok;
}

totp_db_status totp_db_decrypt(
    std::span<const u8> file, const totp_header &header, const SecureBuffer &key, totp_db *out, std::string *detail) {
    if (file.size() < TOTP_HEADER_SIZE + TOTP_TAG_SIZE || key.size() != TOTP_KEY_SIZE) {
        *detail = "the file is too short";
        return totp_db_status::damaged;
    }

    const std::size_t cipher_len = file.size() - TOTP_HEADER_SIZE;

    SecureBuffer payload;
    if (!payload.allocate(cipher_len - TOTP_TAG_SIZE)) {
        return crypto_ready() ? totp_db_status::out_of_memory : totp_db_status::crypto_unavailable;
    }

    unsigned long long payload_len = 0;
    const int result = crypto_aead_xchacha20poly1305_ietf_decrypt(
        payload.data(), &payload_len, nullptr, file.data() + TOTP_HEADER_SIZE, cipher_len, file.data(),
        TOTP_HEADER_SIZE, header.nonce, key.data());

    if (result != 0) {
        return totp_db_status::decrypt_failed;
    }

    std::vector<totp_entry> entries;
    const totp_db_status status = parse_payload(payload.view(), header.version, &entries, detail);

    if (status != totp_db_status::ok) {
        return status;
    }

    out->header = header;
    out->payload = std::move(payload); // moves the allocation, the entries' views stay valid
    out->entries = std::move(entries);

    return totp_db_status::ok;
}

totp_db_status totp_db_encrypt(
    const totp_header &header, const SecureBuffer &key, std::span<const totp_entry> entries, std::vector<u8> *file,
    std::string *detail) {
    std::size_t content = 4;

    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (!totp_entry_valid(entries[i], detail)) {
            detail->insert(0, "entry " + std::to_string(i + 1) + ": ");
            return totp_db_status::invalid_entry;
        }

        for (std::size_t j = 0; j < i; ++j) {
            if (entries[j].label == entries[i].label) {
                *detail = "two entries share a label";
                return totp_db_status::invalid_entry;
            }
        }
        content += entry_size(entries[i]);
    }

    if (entries.size() > UINT32_MAX || key.size() != TOTP_KEY_SIZE) {
        *detail = "too many entries or no key";
        return totp_db_status::invalid_entry;
    }

    const std::size_t padded = (content + TOTP_PAYLOAD_BLOCK - 1) / TOTP_PAYLOAD_BLOCK * TOTP_PAYLOAD_BLOCK;
    SecureBuffer payload;

    if (!payload.allocate(padded)) {
        return crypto_ready() ? totp_db_status::out_of_memory : totp_db_status::crypto_unavailable;
    }

    std::memset(payload.data(), 0, padded); // sodium_malloc fills with a canary pattern
    write_u32(payload.data(), static_cast<u32>(entries.size()));
    u8 *p = payload.data() + 4;

    for (const totp_entry &entry : entries) {
        p = write_entry(p, entry);
    }

    totp_header fresh = header;
    randombytes_buf(fresh.nonce, TOTP_NONCE_SIZE);
    file->assign(TOTP_HEADER_SIZE + padded + TOTP_TAG_SIZE, 0);
    write_header_bytes(fresh, file->data());
    unsigned long long cipher_len = 0;
    crypto_aead_xchacha20poly1305_ietf_encrypt(
        file->data() + TOTP_HEADER_SIZE, &cipher_len, payload.data(), padded, file->data(), TOTP_HEADER_SIZE, nullptr,
        fresh.nonce, key.data());

    return totp_db_status::ok;
}
