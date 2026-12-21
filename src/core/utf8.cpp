#include "core/utf8.h"

#include "core/types.h"

#include <cstddef>

std::size_t utf8_sequence_length(std::string_view text, std::size_t pos) {
    if (pos >= text.size()) {
        return 0;
    }

    const u8 lead = static_cast<u8>(text[pos]);
    if (lead < 0x80) {
        return 1;
    }

    // allowed range of the second byte narrows per lead byte, which excludes overlong forms,
    // surrogates and values past U+10FFFF
    std::size_t length = 0;
    u8 low = 0x80;
    u8 high = 0xbf;
    if (lead >= 0xc2 && lead <= 0xdf) {
        length = 2;
    } else if (lead == 0xe0) {
        length = 3;
        low = 0xa0;
    } else if (lead == 0xed) {
        length = 3;
        high = 0x9f;
    } else if (lead >= 0xe1 && lead <= 0xef) {
        length = 3;
    } else if (lead == 0xf0) {
        length = 4;
        low = 0x90;
    } else if (lead == 0xf4) {
        length = 4;
        high = 0x8f;
    } else if (lead >= 0xf1 && lead <= 0xf3) {
        length = 4;
    } else {
        return 0;
    }

    if (text.size() - pos < length) {
        return 0;
    }

    const u8 second = static_cast<u8>(text[pos + 1]);
    if (second < low || second > high) {
        return 0;
    }

    for (std::size_t k = 2; k < length; ++k) {
        const u8 next = static_cast<u8>(text[pos + k]);
        if (next < 0x80 || next > 0xbf) {
            return 0;
        }
    }

    return length;
}

char32_t utf8_decode_at(std::string_view text, std::size_t pos, std::size_t length) {
    constexpr u8 LEAD_BITS[] = {0, 0x7f, 0x1f, 0x0f, 0x07};
    char32_t c = static_cast<u8>(text[pos]) & LEAD_BITS[length];

    for (std::size_t k = 1; k < length; ++k) {
        c = (c << 6) | (static_cast<u8>(text[pos + k]) & 0x3f);
    }

    return c;
}

void utf8_append(std::string *out, char32_t c) {
    if (c < 0x80) {
        out->push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        out->push_back(static_cast<char>(0xc0 | (c >> 6)));
        out->push_back(static_cast<char>(0x80 | (c & 0x3f)));
    } else if (c < 0x10000) {
        out->push_back(static_cast<char>(0xe0 | (c >> 12)));
        out->push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3f)));
        out->push_back(static_cast<char>(0x80 | (c & 0x3f)));
    } else {
        out->push_back(static_cast<char>(0xf0 | (c >> 18)));
        out->push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3f)));
        out->push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3f)));
        out->push_back(static_cast<char>(0x80 | (c & 0x3f)));
    }
}

bool utf8_valid(std::string_view text) {
    std::size_t i = 0;

    while (i < text.size()) {
        const std::size_t length = utf8_sequence_length(text, i);
        if (length == 0) {
            return false;
        }
        i += length;
    }

    return true;
}
