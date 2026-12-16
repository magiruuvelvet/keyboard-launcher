#include "plugins/totp/totp_db.h"
#include "plugins/totp/totp_otp.h"
#include "plugins/totp/totp_secret.h"
#include "plugins/totp/totp_sha1.h"
#include "plugins/totp/totp_uri.h"
#include "test_totp.h"

#include <catch2/catch_test_macros.hpp>
#include <sodium.h>

#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

std::string hex(std::span<const u8> bytes) {
    std::string out(bytes.size() * 2 + 1, '\0');
    sodium_bin2hex(out.data(), out.size(), bytes.data(), bytes.size());
    out.pop_back();
    return out;
}

std::string hmac_sha1_hex(std::span<const u8> key, std::string_view message) {
    u8 mac[TOTP_SHA1_SIZE];
    totp_hmac_sha1(key, test_totp_bytes(message), mac);
    return hex(mac);
}

std::string code_at(const totp_params &params, std::string_view secret, s64 unix_time) {
    char code[TOTP_MAX_CODE_LEN];
    const std::size_t len = totp_code(params, test_totp_bytes(secret), totp_counter(unix_time, params.period), code);
    return std::string{code, len};
}

// the decoded bytes as text, or "<refused>"
std::string base32(std::string_view text) {
    u8 out[TOTP_MAX_SECRET];
    std::size_t len = 0;
    if (!totp_base32_decode(text, out, &len)) {
        return "<refused>";
    }
    return std::string{reinterpret_cast<const char *>(out), len};
}

std::string base64(std::string_view text) {
    u8 out[TOTP_MAX_SECRET];
    std::size_t len = 0;
    if (!totp_base64_decode(text, out, &len)) {
        return "<refused>";
    }
    return std::string{reinterpret_cast<const char *>(out), len};
}

struct parsed_uri final {
    totp_uri_status status = totp_uri_status::ok;
    totp_params params;
    std::string secret;
};

parsed_uri parse_uri(std::string_view uri, bool force_steam = false) {
    parsed_uri out;
    u8 secret[TOTP_MAX_SECRET];
    std::size_t len = 0;
    out.status = totp_uri_parse(uri, force_steam, &out.params, secret, &len);
    if (out.status == totp_uri_status::ok) {
        out.secret.assign(reinterpret_cast<const char *>(secret), len);
    }
    return out;
}

totp_uri_status uri_status(std::string_view uri) {
    return parse_uri(uri).status;
}

bool params_equal(const totp_params &a, const totp_params &b) {
    return a.format == b.format && a.algorithm == b.algorithm && a.digits == b.digits && a.period == b.period;
}

constexpr totp_params STEAM{TOTP_FORMAT_STEAM, TOTP_ALGORITHM_SHA1, TOTP_STEAM_DIGITS, TOTP_STEAM_PERIOD};

// a database file and the key that opens it
struct sealed final {
    totp_header header;
    SecureBuffer key;
    std::vector<u8> file;
};

sealed seal(std::span<const totp_entry> entries) {
    sealed out;
    out.header = test_totp_header();
    REQUIRE(totp_db_derive_key("passphrase", out.header, &out.key) == totp_db_status::ok);
    std::string detail;
    REQUIRE(totp_db_encrypt(out.header, out.key, entries, &out.file, &detail) == totp_db_status::ok);
    return out;
}

totp_db_status encrypt_status(std::span<const totp_entry> entries) {
    const totp_header header = test_totp_header();
    SecureBuffer key;
    REQUIRE(key.allocate(TOTP_KEY_SIZE));
    std::memset(key.data(), 7, TOTP_KEY_SIZE);
    std::vector<u8> file;
    std::string detail;
    return totp_db_encrypt(header, key, entries, &file, &detail);
}

totp_db_status decrypt_status(const sealed &s) {
    totp_header header;
    const totp_db_status status = totp_db_parse_header(s.file, &header);
    if (status != totp_db_status::ok) {
        return status;
    }
    totp_db db;
    std::string detail;
    return totp_db_decrypt(s.file, header, s.key, &db, &detail);
}

// the decrypted payload of a sealed file
std::vector<u8> open_payload(const sealed &s) {
    std::vector<u8> payload(s.file.size() - TOTP_HEADER_SIZE - TOTP_TAG_SIZE);
    REQUIRE(
        crypto_aead_xchacha20poly1305_ietf_decrypt(
            payload.data(), nullptr, nullptr, s.file.data() + TOTP_HEADER_SIZE, s.file.size() - TOTP_HEADER_SIZE,
            s.file.data(), TOTP_HEADER_SIZE, s.file.data() + 36, s.key.data()) == 0);
    return payload;
}

// encrypts payload into s under its header and nonce, which yields a file the AEAD accepts
void reseal(sealed *s, const std::vector<u8> &payload) {
    s->file.resize(TOTP_HEADER_SIZE + payload.size() + TOTP_TAG_SIZE);
    crypto_aead_xchacha20poly1305_ietf_encrypt(
        s->file.data() + TOTP_HEADER_SIZE, nullptr, payload.data(), payload.size(), s->file.data(), TOTP_HEADER_SIZE,
        nullptr, s->file.data() + 36, s->key.data());
}

void put_u16(std::vector<u8> *out, std::size_t value) {
    out->push_back(static_cast<u8>(value));
    out->push_back(static_cast<u8>(value >> 8));
}

void put_text(std::vector<u8> *out, std::string_view text) {
    put_u16(out, text.size());
    out->insert(out->end(), text.begin(), text.end());
}

void put_u32(std::vector<u8> *out, u32 value) {
    for (u32 i = 0; i < 4; ++i) {
        out->push_back(static_cast<u8>(value >> (i * 8)));
    }
}

// one entry in the file encoding of format version 1, which has no flags
void put_entry_v1(
    std::vector<u8> *out, std::string_view label, u8 image_kind, std::string_view image, totp_params params) {
    put_text(out, label);
    out->push_back(image_kind);
    put_text(out, image);
    out->push_back(params.format);
    out->push_back(params.algorithm);
    out->push_back(params.digits);
    put_u32(out, params.period);
    put_text(out, "secret");
}

// one entry in the file encoding of the current format version
void put_entry(
    std::vector<u8> *out, std::string_view label, u8 image_kind, std::string_view image, totp_params params,
    u32 flags = 0) {
    put_entry_v1(out, label, image_kind, image, params);
    put_u32(out, flags);
}

// a payload of count and body, zero-padded to the next multiple of 1024 bytes
std::vector<u8> payload_of(u32 count, const std::vector<u8> &body) {
    std::vector<u8> out{static_cast<u8>(count), 0, 0, 0};
    out.insert(out.end(), body.begin(), body.end());
    out.resize((out.size() + 1023) / 1024 * 1024, 0);
    return out;
}

} // namespace

TEST_CASE("totp: HMAC-SHA1 matches RFC 2202", "[plugins][totp]") {
    const std::vector<u8> key_0b(20, 0x0b);
    CHECK(hmac_sha1_hex(key_0b, "Hi There") == "b617318655057264e28bc0b6fb378c8ef146be00");
    CHECK(
        hmac_sha1_hex(test_totp_bytes("Jefe"), "what do ya want for nothing?") ==
        "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79");

    const std::vector<u8> key_aa(80, 0xaa);
    CHECK(
        hmac_sha1_hex(key_aa, "Test Using Larger Than Block-Size Key - Hash Key First") ==
        "aa4ae5e15272d00e95705637ce8a3b55ed402112");
    CHECK(
        hmac_sha1_hex(key_aa, "Test Using Larger Than Block-Size Key and Larger Than One Block-Size Data") ==
        "e8e99d0f45237d786d6bbaa7965c7808bbff1a91");
}

TEST_CASE("totp: truncated values and HOTP codes match RFC 4226 appendix D", "[plugins][totp]") {
    const std::span<const u8> secret = test_totp_bytes("12345678901234567890");
    const u32 truncated[] = {
        0x4c93cf18,
        0x41397eea,
        0x082fef30,
        0x66ef7655,
        0x61c5938a,
        0x33c083d4,
        0x7256c032,
        0x04e5b397,
        0x2823443f,
        0x2679dc69,
    };

    const char *codes[] = {
        "755224",
        "287082",
        "359152",
        "969429",
        "338314",
        "254676",
        "287922",
        "162583",
        "399871",
        "520489",
    };

    for (u64 counter = 0; counter < 10; ++counter) {
        CHECK(totp_truncated(TOTP_ALGORITHM_SHA1, secret, counter) == truncated[counter]);
        char code[TOTP_MAX_CODE_LEN];
        const std::size_t len = totp_code(totp_params{}, secret, counter, code);
        CHECK(std::string{code, len} == codes[counter]);
    }
}

TEST_CASE("totp: codes match RFC 6238 appendix B for every algorithm", "[plugins][totp]") {
    const std::string_view sha1_seed = "12345678901234567890";
    const std::string_view sha256_seed = "12345678901234567890123456789012";
    const std::string_view sha512_seed = "1234567890123456789012345678901234567890123456789012345678901234";
    const totp_params sha1{TOTP_FORMAT_DECIMAL, TOTP_ALGORITHM_SHA1, 8, 30};
    const totp_params sha256{TOTP_FORMAT_DECIMAL, TOTP_ALGORITHM_SHA256, 8, 30};
    const totp_params sha512{TOTP_FORMAT_DECIMAL, TOTP_ALGORITHM_SHA512, 8, 30};

    struct vector final {
        s64 time;
        const char *sha1;
        const char *sha256;
        const char *sha512;
    };

    const vector vectors[] = {
        {59, "94287082", "46119246", "90693936"},
        {1111111109, "07081804", "68084774", "25091201"},
        {1111111111, "14050471", "67062674", "99943326"},
        {1234567890, "89005924", "91819424", "93441116"},
        {2000000000, "69279037", "90698825", "38618901"},
        {20000000000, "65353130", "77737706", "47863826"},
    };

    for (const vector &v : vectors) {
        CHECK(code_at(sha1, sha1_seed, v.time) == v.sha1);
        CHECK(code_at(sha256, sha256_seed, v.time) == v.sha256);
        CHECK(code_at(sha512, sha512_seed, v.time) == v.sha512);
    }
}

TEST_CASE("totp: Steam codes match KeePassXC's vectors", "[plugins][totp]") {
    const std::string secret = base32("63BEDWCQZKTQWPESARIERL5DTTQFCJTK");
    CHECK(code_at(STEAM, secret, 1511200518) == "FR8RV");
    CHECK(code_at(STEAM, secret, 1511200714) == "9P3VP");
}

TEST_CASE("totp: Base32 follows RFC 4648 section 10 with lenient input", "[plugins][totp]") {
    CHECK(base32("MY======") == "f");
    CHECK(base32("MZXQ====") == "fo");
    CHECK(base32("MZXW6===") == "foo");
    CHECK(base32("MZXW6YQ=") == "foob");
    CHECK(base32("MZXW6YTB") == "fooba");
    CHECK(base32("MZXW6YTBOI======") == "foobar");

    CHECK(base32("mzxw6ytboi") == "foobar");
    CHECK(base32("MZXW 6YTB-OI") == "foobar");

    CHECK(base32("") == "<refused>");
    CHECK(base32("====") == "<refused>");
    CHECK(base32("MZXW1YTB") == "<refused>");
    CHECK(base32("MZ") == "<refused>");     // non-zero trailing bits
    CHECK(base32("MZXW6Y") == "<refused>"); // a whole character left unused
    CHECK(base32("MY==MY") == "<refused>");
}

TEST_CASE("totp: Base64 follows RFC 4648 section 10 with lenient input", "[plugins][totp]") {
    CHECK(base64("Zg==") == "f");
    CHECK(base64("Zm8=") == "fo");
    CHECK(base64("Zm9v") == "foo");
    CHECK(base64("Zm9vYg==") == "foob");
    CHECK(base64("Zm9vYmE=") == "fooba");
    CHECK(base64("Zm9vYmFy") == "foobar");

    CHECK(base64("Zm9vYg") == "foob");
    CHECK(base64("Zm9v YmFy") == "foobar");

    CHECK(base64("") == "<refused>");
    CHECK(base64("Zh") == "<refused>");       // non-zero trailing bits
    CHECK(base64("Zm9v-mFy") == "<refused>"); // URL-safe alphabet
    CHECK(base64("Zg==Zg") == "<refused>");
}

TEST_CASE("totp: otpauth URIs give the format and its parameters", "[plugins][totp]") {
    const parsed_uri plain =
        parse_uri("otpauth://totp/Example:alice@example.com?secret=JBSWY3DPEHPK3PXP&issuer=Example");
    REQUIRE(plain.status == totp_uri_status::ok);
    CHECK(params_equal(plain.params, totp_params{}));
    CHECK(plain.secret == "Hello!\xDE\xAD\xBE\xEF");

    const parsed_uri custom = parse_uri("OTPAUTH://TOTP/x?secret=jbsw%59&algorithm=sha256&digits=8&period=60&image=x");
    REQUIRE(custom.status == totp_uri_status::ok);
    CHECK(params_equal(custom.params, totp_params{TOTP_FORMAT_DECIMAL, TOTP_ALGORITHM_SHA256, 8, 60}));
    CHECK(custom.secret == "Hel");

    CHECK(
        parse_uri("otpauth://totp/x?secret=MY&algorithm=SHA512&digits=10&period=86400").status == totp_uri_status::ok);
}

TEST_CASE("totp: Steam URIs by type, encoder or forced mode", "[plugins][totp]") {
    for (const std::string_view uri : {
             "otpauth://steam/x?secret=MY",
             "otpauth://totp/x?secret=MY&encoder=Steam",
             "otpauth://totp/x?secret=MY&encoder=steam&algorithm=SHA1&digits=5&period=30",
         }) {
        const parsed_uri parsed = parse_uri(uri);
        REQUIRE(parsed.status == totp_uri_status::ok);
        CHECK(params_equal(parsed.params, STEAM));
    }
    const parsed_uri forced = parse_uri("otpauth://totp/x?secret=MY", true);
    REQUIRE(forced.status == totp_uri_status::ok);
    CHECK(params_equal(forced.params, STEAM));

    CHECK(uri_status("otpauth://steam/x?secret=MY&algorithm=SHA256") == totp_uri_status::invalid_algorithm);
    CHECK(uri_status("otpauth://steam/x?secret=MY&digits=6") == totp_uri_status::invalid_digits);
    CHECK(uri_status("otpauth://totp/x?secret=MY&encoder=steam&period=60") == totp_uri_status::invalid_period);
    CHECK(uri_status("otpauth://totp/x?secret=MY&encoder=yandex") == totp_uri_status::unknown_encoder);
}

TEST_CASE("totp: exported URIs carry every parameter and read back unchanged", "[plugins][totp]") {
    const totp_params decimal{TOTP_FORMAT_DECIMAL, TOTP_ALGORITHM_SHA256, 8, 60};
    CHECK(
        totp_uri_format("a b/\xC3\xA9", decimal, test_totp_bytes("Hello!\xDE\xAD\xBE\xEF")) ==
        "otpauth://totp/a%20b%2F%C3%A9?secret=JBSWY3DPEHPK3PXP&algorithm=SHA256&digits=8&period=60");

    // secret lengths that leave each possible count of trailing bits
    for (const std::string_view secret : {"f", "fo", "foo", "foob", "fooba"}) {
        for (const totp_params &params : {decimal, STEAM}) {
            const parsed_uri parsed = parse_uri(totp_uri_format("x", params, test_totp_bytes(secret)));
            REQUIRE(parsed.status == totp_uri_status::ok);
            CHECK(params_equal(parsed.params, params));
            CHECK(parsed.secret == secret);
        }
    }
}

TEST_CASE("totp: otpauth URIs are refused", "[plugins][totp]") {
    CHECK(uri_status("https://totp/x?secret=MY") == totp_uri_status::unknown_scheme);
    CHECK(uri_status("otpauth-migration://offline?data=AAAA") == totp_uri_status::unknown_scheme);
    CHECK(uri_status("otpauth://hotp/x?secret=MY&counter=1") == totp_uri_status::unsupported_type);
    CHECK(uri_status("otpauth://totp/x?issuer=x") == totp_uri_status::missing_secret);
    CHECK(uri_status("otpauth://totp/x?secret=MY&secret=MY") == totp_uri_status::repeated_parameter);
    CHECK(uri_status("otpauth://totp/x?secret=MY&issuer=a%2") == totp_uri_status::bad_escape);
    CHECK(uri_status("otpauth://totp/x?secret=MY&issuer=%zz") == totp_uri_status::bad_escape);
    CHECK(uri_status("otpauth://totp/x?secret=M1") == totp_uri_status::invalid_secret);
    CHECK(uri_status("otpauth://totp/x?secret=MY&algorithm=MD5") == totp_uri_status::invalid_algorithm);
    CHECK(uri_status("otpauth://totp/x?secret=MY&digits=5") == totp_uri_status::invalid_digits);
    CHECK(uri_status("otpauth://totp/x?secret=MY&digits=11") == totp_uri_status::invalid_digits);
    CHECK(uri_status("otpauth://totp/x?secret=MY&period=0") == totp_uri_status::invalid_period);
    CHECK(uri_status("otpauth://totp/x?secret=MY&period=86401") == totp_uri_status::invalid_period);
}

TEST_CASE("totp: a database round trip keeps every field and orders by label", "[plugins][totp]") {
    totp_entry github = test_totp_entry("github", "secret-1");
    github.image_kind = TOTP_IMAGE_FILE;
    github.image = "icons/github.svg";
    totp_entry steam = test_totp_entry("Steam", "secret-2", STEAM);
    steam.image_kind = TOTP_IMAGE_TEXT;
    steam.image = "S";
    totp_entry bank = test_totp_entry("bank", "secret-3", {TOTP_FORMAT_DECIMAL, TOTP_ALGORITHM_SHA512, 8, 60});
    bank.image_kind = TOTP_IMAGE_ICON;
    bank.image = "bank";
    bank.flags = TOTP_FLAG_OBSOLETE;
    const totp_entry entries[] = {github, steam, bank};

    const sealed s = seal(entries);
    CHECK((s.file.size() - TOTP_HEADER_SIZE - TOTP_TAG_SIZE) % TOTP_PAYLOAD_BLOCK == 0);

    totp_header header;
    REQUIRE(totp_db_parse_header(s.file, &header) == totp_db_status::ok);
    CHECK(totp_db_same_kdf(header, s.header));
    totp_db db;
    std::string detail;
    REQUIRE(totp_db_decrypt(s.file, header, s.key, &db, &detail) == totp_db_status::ok);

    REQUIRE(db.entries.size() == 3);
    const totp_entry *expected[] = {&steam, &bank, &github}; // bytewise, uppercase first
    for (std::size_t i = 0; i < 3; ++i) {
        const totp_entry &got = db.entries[i];
        CHECK(got.label == expected[i]->label);
        CHECK(got.image_kind == expected[i]->image_kind);
        CHECK(got.image == expected[i]->image);
        CHECK(params_equal(got.params, expected[i]->params));
        CHECK(hex(got.secret) == hex(expected[i]->secret));
        CHECK(got.flags == expected[i]->flags);
    }
}

TEST_CASE("totp: every write uses a fresh nonce under the same salt", "[plugins][totp]") {
    const totp_entry entries[] = {test_totp_entry("a", "secret")};
    const sealed s = seal(entries);
    std::vector<u8> again;
    std::string detail;
    REQUIRE(totp_db_encrypt(s.header, s.key, entries, &again, &detail) == totp_db_status::ok);

    totp_header first;
    totp_header second;
    REQUIRE(totp_db_parse_header(s.file, &first) == totp_db_status::ok);
    REQUIRE(totp_db_parse_header(again, &second) == totp_db_status::ok);
    CHECK(totp_db_same_kdf(first, second));
    CHECK(std::memcmp(first.nonce, second.nonce, TOTP_NONCE_SIZE) != 0);
}

TEST_CASE("totp: the header refuses with the offending field", "[plugins][totp]") {
    const totp_entry entries[] = {test_totp_entry("a", "secret")};
    const sealed valid = seal(entries);

    const auto status_with = [&valid](std::size_t offset, u8 value) {
        std::vector<u8> file = valid.file;
        file[offset] = value;
        totp_header header;
        return totp_db_parse_header(file, &header);
    };
    CHECK(status_with(0, 'X') == totp_db_status::not_a_database);
    CHECK(status_with(8, 0) == totp_db_status::unknown_version);
    CHECK(status_with(8, 3) == totp_db_status::unknown_version);
    CHECK(status_with(10, 2) == totp_db_status::unknown_kdf);
    CHECK(status_with(11, 2) == totp_db_status::unknown_aead);
    CHECK(status_with(12, 0) == totp_db_status::ops_limit_range);
    CHECK(status_with(12, 17) == totp_db_status::ops_limit_range);
    CHECK(status_with(17, 0) == totp_db_status::mem_limit_range);    // 0 KiB
    CHECK(status_with(18, 0x11) == totp_db_status::mem_limit_range); // 1122304 KiB

    totp_header header;
    const std::vector<u8> truncated(valid.file.begin(), valid.file.begin() + 70);
    CHECK(totp_db_parse_header(truncated, &header) == totp_db_status::damaged);
}

TEST_CASE("totp: a tampered header or payload fails decryption", "[plugins][totp]") {
    const totp_entry entries[] = {test_totp_entry("a", "secret")};

    sealed header_tampered = seal(entries);
    header_tampered.file[40] ^= 1; // nonce
    CHECK(decrypt_status(header_tampered) == totp_db_status::decrypt_failed);

    sealed payload_tampered = seal(entries);
    payload_tampered.file[TOTP_HEADER_SIZE + 5] ^= 1;
    CHECK(decrypt_status(payload_tampered) == totp_db_status::decrypt_failed);

    sealed wrong_key = seal(entries);
    REQUIRE(totp_db_derive_key("other", wrong_key.header, &wrong_key.key) == totp_db_status::ok);
    CHECK(decrypt_status(wrong_key) == totp_db_status::decrypt_failed);
}

TEST_CASE("totp: a damaged payload refuses the whole file", "[plugins][totp]") {
    const totp_entry entries[] = {test_totp_entry("a", "secret"), test_totp_entry("b", "secret")};

    sealed padding = seal(entries);
    std::vector<u8> payload = open_payload(padding);
    payload.back() = 1;
    reseal(&padding, payload);
    CHECK(decrypt_status(padding) == totp_db_status::damaged);

    sealed trailing = seal(entries);
    payload = open_payload(trailing);
    payload.resize(payload.size() + TOTP_PAYLOAD_BLOCK, 0);
    reseal(&trailing, payload);
    CHECK(decrypt_status(trailing) == totp_db_status::damaged);

    sealed count = seal(entries);
    payload = open_payload(count);
    payload[0] = 200;
    reseal(&count, payload);
    CHECK(decrypt_status(count) == totp_db_status::damaged);
}

TEST_CASE("totp: an invalid entry in the file refuses the whole file", "[plugins][totp]") {
    const totp_entry entries[] = {test_totp_entry("a", "secret")};
    const auto status_of = [&entries](u32 count, const std::vector<u8> &body) {
        sealed s = seal(entries);
        reseal(&s, payload_of(count, body));
        return decrypt_status(s);
    };

    std::vector<u8> valid;
    put_entry(&valid, "a", TOTP_IMAGE_FILE, "icons/a.svg", totp_params{});
    CHECK(status_of(1, valid) == totp_db_status::ok);

    std::vector<u8> duplicate;
    put_entry(&duplicate, "a", TOTP_IMAGE_NONE, "", totp_params{});
    put_entry(&duplicate, "a", TOTP_IMAGE_NONE, "", totp_params{});
    CHECK(status_of(2, duplicate) == totp_db_status::invalid_entry);

    for (const std::string_view path : {"./a.svg", "/icons/a.svg", "icons//a.svg", "icons/../a.svg", "icons/"}) {
        std::vector<u8> body;
        put_entry(&body, "a", TOTP_IMAGE_FILE, path, totp_params{});
        CHECK(status_of(1, body) == totp_db_status::invalid_entry);
    }

    std::vector<u8> steam_decimal;
    put_entry(&steam_decimal, "a", TOTP_IMAGE_NONE, "", {TOTP_FORMAT_STEAM, TOTP_ALGORITHM_SHA1, 6, 30});
    CHECK(status_of(1, steam_decimal) == totp_db_status::invalid_entry);

    std::vector<u8> unknown_flag;
    put_entry(&unknown_flag, "a", TOTP_IMAGE_NONE, "", totp_params{}, 0x80000000);
    CHECK(status_of(1, unknown_flag) == totp_db_status::invalid_entry);
}

TEST_CASE("totp: a version 1 file is read without flags and rewritten as version 2", "[plugins][totp]") {
    const totp_entry entries[] = {test_totp_entry("a", "secret")};
    sealed s = seal(entries);
    s.file[8] = 1;
    std::vector<u8> body;
    put_entry_v1(&body, "a", TOTP_IMAGE_ICON, "github", totp_params{});
    reseal(&s, payload_of(1, body));

    totp_header header;
    REQUIRE(totp_db_parse_header(s.file, &header) == totp_db_status::ok);
    totp_db db;
    std::string detail;
    REQUIRE(totp_db_decrypt(s.file, header, s.key, &db, &detail) == totp_db_status::ok);
    REQUIRE(db.entries.size() == 1);
    CHECK(db.entries[0].image == "github");
    CHECK(db.entries[0].flags == 0);

    std::vector<u8> rewritten;
    REQUIRE(totp_db_encrypt(header, s.key, db.entries, &rewritten, &detail) == totp_db_status::ok);
    CHECK(rewritten[8] == 2);
    CHECK(rewritten[9] == 0);
    sealed again{header, std::move(s.key), std::move(rewritten)};
    CHECK(decrypt_status(again) == totp_db_status::ok);
}

TEST_CASE("totp: entries violating the format are never written", "[plugins][totp]") {
    const auto refused = [](const totp_entry &entry) {
        const totp_entry entries[] = {entry};
        return encrypt_status(entries) == totp_db_status::invalid_entry;
    };

    CHECK_FALSE(refused(test_totp_entry("a", "secret")));
    CHECK(refused(test_totp_entry("", "secret")));
    CHECK(refused(test_totp_entry("tab\there", "secret")));
    CHECK(refused(test_totp_entry("c1\xC2\x85", "secret")));
    CHECK(refused(test_totp_entry("a", "")));
    CHECK(refused(test_totp_entry("a", std::string(TOTP_MAX_SECRET + 1, 'x'))));

    CHECK(refused(test_totp_entry("a", "secret", {TOTP_FORMAT_STEAM, TOTP_ALGORITHM_SHA256, 5, 30})));
    CHECK(refused(test_totp_entry("a", "secret", {TOTP_FORMAT_STEAM, TOTP_ALGORITHM_SHA1, 5, 60})));
    CHECK(refused(test_totp_entry("a", "secret", {TOTP_FORMAT_DECIMAL, TOTP_ALGORITHM_SHA1, 5, 30})));
    CHECK(refused(test_totp_entry("a", "secret", {TOTP_FORMAT_DECIMAL, TOTP_ALGORITHM_SHA1, 6, 0})));

    totp_entry long_glyph = test_totp_entry("a", "secret");
    long_glyph.image_kind = TOTP_IMAGE_TEXT;
    const std::string glyph(TOTP_MAX_TEXT_IMAGE + 1, 'x');
    long_glyph.image = glyph;
    CHECK(refused(long_glyph));

    totp_entry kind_without_image = test_totp_entry("a", "secret");
    kind_without_image.image_kind = TOTP_IMAGE_ICON;
    CHECK(refused(kind_without_image));

    totp_entry unknown_flag = test_totp_entry("a", "secret");
    unknown_flag.flags = TOTP_FLAG_OBSOLETE | 1u << 1;
    CHECK(refused(unknown_flag));

    const totp_entry twice[] = {test_totp_entry("a", "x"), test_totp_entry("a", "y")};
    CHECK(encrypt_status(twice) == totp_db_status::invalid_entry);
}
