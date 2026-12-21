#include "plugins/jmdict/jmdict_text.h"

#include "core/fold.h"
#include "core/types.h"
#include "core/utf8.h"

#include <unicode/uscript.h>

#include <cstddef>

namespace {

bool kana(char32_t c) {
    const UChar32 u = static_cast<UChar32>(c);
    return uscript_hasScript(u, USCRIPT_HIRAGANA) || uscript_hasScript(u, USCRIPT_KATAKANA);
}

bool japanese(char32_t c) {
    return kana(c) || uscript_hasScript(static_cast<UChar32>(c), USCRIPT_HAN);
}

// calls fn for each valid code point until it returns false. false when fn did
template<typename F>
bool each_code_point(std::string_view text, F fn) {
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t length = utf8_sequence_length(text, pos);
        if (length == 0) {
            ++pos;
            continue;
        }
        if (!fn(utf8_decode_at(text, pos, length))) {
            return false;
        }
        pos += length;
    }
    return true;
}

} // namespace

bool jmdict_has_japanese(std::string_view text) {
    return !each_code_point(text, [](char32_t c) {
        return !japanese(c);
    });
}

bool jmdict_kana_only(std::string_view text) {
    return !text.empty() && each_code_point(text, [](char32_t c) {
        return kana(c);
    });
}

bool jmdict_ends_in_kana(std::string_view text) {
    char32_t last = 0;
    each_code_point(text, [&last](char32_t c) {
        last = c;
        return true;
    });
    return last != 0 && kana(last);
}

std::string jmdict_hiragana(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t length = utf8_sequence_length(text, pos);
        if (length == 3) {
            const char32_t c = utf8_decode_at(text, pos, length);
            if (c >= 0x30A1 && c <= 0x30F6) {
                utf8_append(&out, c - 0x60);
                pos += length;
                continue;
            }
        }
        const std::size_t step = length == 0 ? 1 : length;
        out.append(text.substr(pos, step));
        pos += step;
    }
    return out;
}

std::string jmdict_reading_match(std::string_view reading) {
    std::string out;
    for (const char c : jmdict_hiragana(reading)) {
        if (c != '.' && c != '-') {
            out.push_back(c);
        }
    }
    return out;
}

std::string jmdict_whole_form(std::string_view folded) {
    std::string out;
    u32 depth = 0;
    bool pending_space = false;
    std::size_t pos = 0;
    while (pos < folded.size()) {
        const char c = folded[pos];
        if (c == '(') {
            ++depth;
            ++pos;
            continue;
        }
        if (c == ')' && depth > 0) {
            --depth;
            ++pos;
            continue;
        }
        if (depth > 0) {
            ++pos;
            continue;
        }
        const std::size_t space = fold_white_space_length(folded, pos);
        if (space != 0) {
            pending_space = !out.empty();
            pos += space;
            continue;
        }
        if (pending_space) {
            out.push_back(' ');
            pending_space = false;
        }
        out.push_back(c);
        ++pos;
    }
    return out;
}

std::vector<std::string_view> jmdict_split_terms(std::string_view text) {
    std::vector<std::string_view> terms;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t space = fold_white_space_length(text, pos);
        if (space != 0) {
            pos += space;
            continue;
        }
        std::size_t end = pos + 1;
        while (end < text.size() && fold_white_space_length(text, end) == 0) {
            ++end;
        }
        terms.push_back(text.substr(pos, end - pos));
        pos = end;
    }
    return terms;
}

char32_t jmdict_first_code_point(std::string_view text) {
    const std::size_t length = utf8_sequence_length(text, 0);
    return length == 0 ? 0 : utf8_decode_at(text, 0, length);
}

std::vector<char32_t> jmdict_code_points(std::string_view text) {
    std::vector<char32_t> out;
    each_code_point(text, [&out](char32_t c) {
        out.push_back(c);
        return true;
    });
    return out;
}
