#pragma once

#include <QString>

#include <string_view>

// UTF-8 from core into a window text
inline QString ui_qstring(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}
