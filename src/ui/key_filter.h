#pragma once

#include "ui/keys.h"

#include <QObject>
#include <QPointF>
#include <Qt>

class QEvent;
class QMouseEvent;
class QWindow;

// runs the commands of the keyboard and pointer model
class KeyTarget {
public:
    virtual ~KeyTarget() = default;

    virtual bool menu_shown() const = 0;
    virtual bool prompting() const = 0;

    // false leaves only the query input's own pointer handling and pressing to close the menu
    virtual bool pointer_events() const = 0;

    // closes the menu if asked, then runs the command. false when the key still goes to the query
    // input
    virtual bool run_key(const key_action &action) = 0;

    // a wheel turn over the window. angle is in eighths of a degree, positive away from the user.
    // pixels is non-zero for devices that report a scroll distance, such as touchpads
    virtual void wheel(int angle, int pixels) = 0;

    // positions in the window's coordinates
    virtual bool over_input(QPointF at) const = 0;

    // a left, middle or right press and its release on the window, without the menu open
    virtual void click(Qt::MouseButton button, QPointF press, QPointF release) = 0;

    // a move on the window with no button held, without the menu open
    virtual void hover(QPointF at) = 0;

    // positions in the menu window's coordinates, which may lie outside it
    virtual bool menu_contains(QPointF at) const = 0;
    virtual void menu_hover(QPointF at) = 0;
    virtual void menu_click(QPointF at) = 0;
};

// handles every key, wheel and mouse button event of the window and every key and mouse event of
// the menu window before their items see it. only left presses, drags and releases that start
// over the query input reach it. wheel turns over the full-text label scroll the window. without
// pointer events, the rest is consumed with no effect, except a middle click on the query input
class KeyFilter final : public QObject {
    QWindow *window;
    QWindow *menu;  // nullptr without a menu window
    QWindow *label; // nullptr without a full-text label
    KeyTarget *target;
    key_state state;
    bool forwarding = false; // a key the menu passed on to the window
    bool input_drag = false; // a left press over the query input, until its release
    Qt::MouseButtons pressed;
    QPointF press_at[3]; // left, middle, right
    // pressed to close the menu: their release has no effect either
    Qt::MouseButtons swallowed;

    bool handle_press(QObject *watched, QEvent *event);
    bool handle_release(QObject *watched, QEvent *event);
    bool handle_window_pointer(const QMouseEvent *event);
    bool handle_menu_pointer(const QMouseEvent *event);
    // a press that closes the menu instead of taking effect
    void dismiss_menu(Qt::MouseButton button);

public:
    explicit KeyFilter(QWindow *window, QWindow *menu, QWindow *label, KeyTarget *target);

    bool eventFilter(QObject *watched, QEvent *event) override;

    KeyFilter(const KeyFilter &) = delete;
    KeyFilter &operator=(const KeyFilter &) = delete;
};
