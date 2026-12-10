#pragma once

#include "ui/keys.h"

#include <QObject>

class QEvent;
class QWindow;

// runs the commands of the keyboard model
class KeyTarget {
public:
    virtual ~KeyTarget() = default;

    virtual bool menu_shown() const = 0;

    // closes the menu if asked, then runs the command. false when the key still goes to the query
    // input
    virtual bool run_key(const key_action &action) = 0;

    // a wheel turn over the window. angle is in eighths of a degree, positive away from the user.
    // pixels is non-zero for devices that report a scroll distance, such as touchpads
    virtual void wheel(int angle, int pixels) = 0;
};

// handles every key and wheel event of the window and every key event of the menu window before
// their items see it
class KeyFilter final : public QObject {
    QWindow *window;
    QWindow *menu; // nullptr without a menu window
    KeyTarget *target;
    key_state state;
    bool forwarding = false; // a key the menu passed on to the window

    bool handle_press(QObject *watched, QEvent *event);
    bool handle_release(QObject *watched, QEvent *event);

public:
    explicit KeyFilter(QWindow *window, QWindow *menu, KeyTarget *target);

    bool eventFilter(QObject *watched, QEvent *event) override;

    KeyFilter(const KeyFilter &) = delete;
    KeyFilter &operator=(const KeyFilter &) = delete;
};
