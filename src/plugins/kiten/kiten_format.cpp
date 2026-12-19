#include "plugins/kiten/kiten_format.h"

#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view IDEOGRAPHIC_COMMA = "\xE3\x80\x81";        // U+3001
constexpr std::string_view LEFT_LENTICULAR_BRACKET = "\xE3\x80\x90";  // U+3010
constexpr std::string_view RIGHT_LENTICULAR_BRACKET = "\xE3\x80\x91"; // U+3011

std::string join(const std::vector<std::string> &parts, std::string_view separator) {
    std::string out;
    for (const std::string &part : parts) {
        if (part.empty()) {
            continue;
        }
        if (!out.empty()) {
            out.append(separator);
        }
        out.append(part);
    }
    return out;
}

} // namespace

std::string kiten_readings_text(const kiten_entry &entry) {
    bool differs = false;
    for (const std::string &reading : entry.readings) {
        differs = differs || (!reading.empty() && reading != entry.word);
    }
    return differs ? join(entry.readings, IDEOGRAPHIC_COMMA) : std::string{};
}

std::string kiten_title(const kiten_entry &entry) {
    const std::string readings = kiten_readings_text(entry);
    std::string out = entry.word;
    if (!readings.empty()) {
        out.append(" ").append(LEFT_LENTICULAR_BRACKET).append(readings).append(RIGHT_LENTICULAR_BRACKET);
    }
    return out;
}

std::string kiten_meanings_text(const kiten_entry &entry) {
    return join(entry.meanings, "; ");
}
