#include "plugins/totp/totp_sha1.h"

#include <sodium.h>

#include <algorithm>
#include <cstring>

namespace {

constexpr std::size_t BLOCK_SIZE = 64;

struct sha1_state final {
    u32 h[5];
    u8 block[BLOCK_SIZE];
    std::size_t block_len;
    u64 total_len;
};

constexpr u32 rotl(u32 value, u32 bits) {
    return (value << bits) | (value >> (32 - bits));
}

void sha1_init(sha1_state *s) {
    s->h[0] = 0x67452301;
    s->h[1] = 0xEFCDAB89;
    s->h[2] = 0x98BADCFE;
    s->h[3] = 0x10325476;
    s->h[4] = 0xC3D2E1F0;
    s->block_len = 0;
    s->total_len = 0;
}

void sha1_compress(sha1_state *s, const u8 *block) {
    u32 w[80];

    for (u32 i = 0; i < 16; ++i) {
        w[i] = static_cast<u32>(block[i * 4]) << 24 |
               static_cast<u32>(block[i * 4 + 1]) << 16 |
               static_cast<u32>(block[i * 4 + 2]) << 8 |
               static_cast<u32>(block[i * 4 + 3]);
    }

    for (u32 i = 16; i < 80; ++i) {
        w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }

    u32 a = s->h[0];
    u32 b = s->h[1];
    u32 c = s->h[2];
    u32 d = s->h[3];
    u32 e = s->h[4];

    for (u32 i = 0; i < 80; ++i) {
        u32 f = 0;
        u32 k = 0;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }
        const u32 next = rotl(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotl(b, 30);
        b = a;
        a = next;
    }

    s->h[0] += a;
    s->h[1] += b;
    s->h[2] += c;
    s->h[3] += d;
    s->h[4] += e;

    sodium_memzero(w, sizeof(w));
}

void sha1_update(sha1_state *s, std::span<const u8> data) {
    s->total_len += data.size();
    std::size_t pos = 0;

    while (pos < data.size()) {
        const std::size_t take = std::min(BLOCK_SIZE - s->block_len, data.size() - pos);
        std::memcpy(s->block + s->block_len, data.data() + pos, take);
        s->block_len += take;
        pos += take;

        if (s->block_len == BLOCK_SIZE) {
            sha1_compress(s, s->block);
            s->block_len = 0;
        }
    }
}

void sha1_final(sha1_state *s, u8 out[TOTP_SHA1_SIZE]) {
    const u64 bit_len = s->total_len * 8;
    s->block[s->block_len++] = 0x80;

    if (s->block_len > BLOCK_SIZE - 8) {
        std::memset(s->block + s->block_len, 0, BLOCK_SIZE - s->block_len);
        sha1_compress(s, s->block);
        s->block_len = 0;
    }

    std::memset(s->block + s->block_len, 0, BLOCK_SIZE - 8 - s->block_len);
    for (u32 i = 0; i < 8; ++i) {
        s->block[BLOCK_SIZE - 1 - i] = static_cast<u8>(bit_len >> (i * 8));
    }

    sha1_compress(s, s->block);

    for (u32 i = 0; i < 5; ++i) {
        out[i * 4] = static_cast<u8>(s->h[i] >> 24);
        out[i * 4 + 1] = static_cast<u8>(s->h[i] >> 16);
        out[i * 4 + 2] = static_cast<u8>(s->h[i] >> 8);
        out[i * 4 + 3] = static_cast<u8>(s->h[i]);
    }

    sodium_memzero(s, sizeof(*s));
}

} // namespace

void totp_sha1(std::span<const u8> data, u8 out[TOTP_SHA1_SIZE]) {
    sha1_state s;
    sha1_init(&s);
    sha1_update(&s, data);
    sha1_final(&s, out);
}

void totp_hmac_sha1(std::span<const u8> key, std::span<const u8> message, u8 out[TOTP_SHA1_SIZE]) {
    // RFC 2104: a key longer than a block is hashed first, a shorter one padded with zeros
    u8 block_key[BLOCK_SIZE] = {};
    if (key.size() > BLOCK_SIZE) {
        totp_sha1(key, block_key);
    } else if (!key.empty()) {
        std::memcpy(block_key, key.data(), key.size());
    }

    u8 pad[BLOCK_SIZE];
    u8 inner[TOTP_SHA1_SIZE];
    sha1_state s;

    for (std::size_t i = 0; i < BLOCK_SIZE; ++i) {
        pad[i] = block_key[i] ^ 0x36;
    }
    sha1_init(&s);
    sha1_update(&s, pad);
    sha1_update(&s, message);
    sha1_final(&s, inner);

    for (std::size_t i = 0; i < BLOCK_SIZE; ++i) {
        pad[i] = block_key[i] ^ 0x5c;
    }
    sha1_init(&s);
    sha1_update(&s, pad);
    sha1_update(&s, inner);
    sha1_final(&s, out);

    sodium_memzero(block_key, sizeof(block_key));
    sodium_memzero(pad, sizeof(pad));
    sodium_memzero(inner, sizeof(inner));
}
