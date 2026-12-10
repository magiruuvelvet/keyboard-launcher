#pragma once

#include "core/i18n.h"

#include <QString>

#include <string_view>

// UTF-8 from core into a window text
inline QString ui_qstring(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// one of the GUI's own window texts, translated
inline QString ui_text(std::string_view context, std::string_view text) {
    return ui_qstring(i18n_text(I18N_HOST_DOMAIN, context, text));
}
