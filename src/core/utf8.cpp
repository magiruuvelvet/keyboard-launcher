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
