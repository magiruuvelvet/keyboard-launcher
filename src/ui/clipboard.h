#pragma once

#include "core/types.h"

#include <QTimer>

#include <string_view>

// the CLIPBOARD selection as the host owns it
class Clipboard final {
    QTimer clear_timer;

public:
    explicit Clipboard();

    // offers text as text/plain;charset=utf-8. a sensitive copy also carries the clipboard
    // manager hint and is cleared after clear_seconds while the host still owns the selection; a
    // later copy supersedes that. the text is overwritten in memory once the selection drops it
    void copy(std::string_view text, bool sensitive, u32 clear_seconds);

    Clipboard(const Clipboard &) = delete;
    Clipboard &operator=(const Clipboard &) = delete;
};
