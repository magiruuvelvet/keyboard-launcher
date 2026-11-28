#include "core/utf8.h"

#include "core/types.h"

#include <cstddef>

bool utf8_valid(std::string_view text) {
    const std::size_t size = text.size();
    std::size_t i = 0;
    while (i < size) {
        const u8 lead = static_cast<u8>(text[i]);
        if (lead < 0x80) {
            ++i;
            continue;
        }

        // allowed range of the second byte narrows per lead byte, which excludes overlong
        // forms, surrogates and values past U+10FFFF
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
            return false;
        }
        if (size - i < length) {
            return false;
        }

        const u8 second = static_cast<u8>(text[i + 1]);
        if (second < low || second > high) {
            return false;
        }
        for (std::size_t k = 2; k < length; ++k) {
            const u8 next = static_cast<u8>(text[i + k]);
            if (next < 0x80 || next > 0xbf) {
                return false;
            }
        }
        i += length;
    }
    return true;
}
