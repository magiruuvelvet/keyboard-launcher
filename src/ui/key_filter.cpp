#include "ui/key_filter.h"

#include <QCoreApplication>
#include <QEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPoint>
#include <QPointF>
#include <QWheelEvent>
#include <QWindow>

namespace {

key_name key_name_of(int key) {
    switch (key) {
        case Qt::Key_Alt:
            return key_name::alt;
        case Qt::Key_Shift:
        case Qt::Key_Control:
        case Qt::Key_Meta:
        case Qt::Key_Super_L:
        case Qt::Key_Super_R:
        case Qt::Key_Hyper_L:
        case Qt::Key_Hyper_R:
        case Qt::Key_AltGr:
        case Qt::Key_CapsLock:
        case Qt::Key_NumLock:
            return key_name::modifier;
        case Qt::Key_Up:
            return key_name::up;
        case Qt::Key_Down:
            return key_name::down;
        case Qt::Key_Left:
            return key_name::left;
        case Qt::Key_Right:
            return key_name::right;
        case Qt::Key_PageUp:
            return key_name::page_up;
        case Qt::Key_PageDown:
            return key_name::page_down;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            return key_name::enter;
        case Qt::Key_Tab:
            return key_name::tab;
        case Qt::Key_Escape:
            return key_name::escape;
        case Qt::Key_Menu:
            return key_name::menu;
        case Qt::Key_U:
            return key_name::u;
        default:
            return key_name::other;
    }
}

u32 modifiers_of(Qt::KeyboardModifiers held) {
    u32 out = 0;
    out |= held.testFlag(Qt::ControlModifier) ? KEY_MOD_CTRL : 0u;
    out |= held.testFlag(Qt::ShiftModifier) ? KEY_MOD_SHIFT : 0u;
    out |= held.testFlag(Qt::AltModifier) ? KEY_MOD_ALT : 0u;
    out |= held.testFlag(Qt::MetaModifier) ? KEY_MOD_META : 0u;
    return out;
}

// index into KeyFilter::press_at, -1 for buttons without an effect
int press_slot(Qt::MouseButton button) {
    switch (button) {
        case Qt::LeftButton:
            return 0;
        case Qt::MiddleButton:
            return 1;
        case Qt::RightButton:
            return 2;
        default:
            return -1;
    }
}

void scroll(KeyTarget *target, const QEvent *event) {
    if (!target->pointer_events()) {
        return;
    }
    const QWheelEvent *wheel = static_cast<const QWheelEvent *>(event);
    target->wheel(wheel->angleDelta().y(), wheel->pixelDelta().y());
}

} // namespace

KeyFilter::KeyFilter(QWindow *window, QWindow *menu, QWindow *label, KeyTarget *target)
    : window(window),
      menu(menu),
      label(label),
      target(target) {
    this->window->installEventFilter(this);
    if (this->menu != nullptr) {
        this->menu->installEventFilter(this);
    }
    if (this->label != nullptr) {
        this->label->installEventFilter(this);
    }
}

bool KeyFilter::eventFilter(QObject *watched, QEvent *event) {
    // the label is transparent for input, yet some window systems still deliver the wheel to it.
    // it shows while the pointer rests, which may be in the middle of scrolling
    if (this->label != nullptr && watched == this->label) {
        if (event->type() != QEvent::Wheel) {
            return false;
        }
        scroll(this->target, event);
        return true;
    }

    if (watched != this->window && (this->menu == nullptr || watched != this->menu)) {
        return false;
    }

    switch (event->type()) {
        case QEvent::KeyPress:
            return this->handle_press(watched, event);
        case QEvent::KeyRelease:
            return this->handle_release(watched, event);
        case QEvent::Wheel:
            if (watched != this->window) {
                return false;
            }
            scroll(this->target, event);
            return true;
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseMove: {
            const QMouseEvent *mouse = static_cast<const QMouseEvent *>(event);
            return watched == this->window ? this->handle_window_pointer(mouse) : this->handle_menu_pointer(mouse);
        }
        case QEvent::Hide:
            // a release that comes after hiding belongs to no click
            if (watched == this->window) {
                this->input_drag = false;
                this->pressed = Qt::NoButton;
                this->swallowed = Qt::NoButton;
            }
            return false;
        case QEvent::FocusIn:
        case QEvent::FocusOut:
        case QEvent::WindowActivate:
        case QEvent::WindowDeactivate:
            keys_interrupt(&this->state);
            return false;
        default:
            return false;
    }
}

bool KeyFilter::handle_press(QObject *watched, QEvent *event) {
    if (this->forwarding) {
        return false;
    }

    const QKeyEvent *key = static_cast<const QKeyEvent *>(event);
    key_press press;
    press.key = key_name_of(key->key());
    press.modifiers = modifiers_of(key->modifiers());
    press.repeat = key->isAutoRepeat();

    const key_mode mode = this->target->prompting()    ? key_mode::prompt
                          : this->target->menu_shown() ? key_mode::menu
                                                       : key_mode::query;
    const key_action action = keys_press(&this->state, press, mode);
    const bool handled = this->target->run_key(action);
    if (handled || watched == this->window) {
        return handled;
    }

    // the menu has no input, the query input takes the key
    this->forwarding = true;
    QCoreApplication::sendEvent(this->window, event);
    this->forwarding = false;
    return true;
}

// while the menu is shown, Qt sends the window's pointer events to the menu window first, which
// consumes them. a press that still arrives here closes the menu as well
bool KeyFilter::handle_window_pointer(const QMouseEvent *event) {
    const Qt::MouseButton button = event->button();
    const QPointF at = event->position();
    const int slot = press_slot(button);

    switch (event->type()) {
        case QEvent::MouseButtonPress:
            keys_interrupt(&this->state);
            if (this->target->menu_shown()) {
                this->dismiss_menu(button);
                return true;
            }
            if (button == Qt::LeftButton && this->target->over_input(at)) {
                this->input_drag = true;
                return false;
            }
            if (slot >= 0) {
                this->pressed |= button;
                this->press_at[slot] = at;
            }
            return true;
        case QEvent::MouseButtonDblClick:
            return !(this->input_drag && button == Qt::LeftButton);
        case QEvent::MouseMove:
            if (this->input_drag) {
                return false;
            }
            if (event->buttons() == Qt::NoButton && this->target->pointer_events()) {
                this->target->hover(at);
            }
            return true;
        case QEvent::MouseButtonRelease:
            if (this->swallowed.testFlag(button)) {
                this->swallowed &= ~button;
                return true;
            }
            if (button == Qt::LeftButton && this->input_drag) {
                this->input_drag = false;
                return false;
            }
            if (slot >= 0 && this->pressed.testFlag(button)) {
                this->pressed &= ~button;
                // middle-click paste belongs to the query input
                const bool input_paste = button == Qt::MiddleButton &&
                                         this->target->over_input(this->press_at[slot]) &&
                                         this->target->over_input(at);
                if (this->target->pointer_events() || input_paste) {
                    this->target->click(button, this->press_at[slot], at);
                }
            }
            return true;
        default:
            return true;
    }
}

bool KeyFilter::handle_menu_pointer(const QMouseEvent *event) {
    const Qt::MouseButton button = event->button();
    const QPointF at = event->position();

    switch (event->type()) {
        case QEvent::MouseButtonPress:
            keys_interrupt(&this->state);
            if (!this->target->menu_contains(at)) {
                this->dismiss_menu(button);
            }
            return true;
        case QEvent::MouseMove:
            if (this->target->pointer_events()) {
                this->target->menu_hover(at);
            }
            return true;
        case QEvent::MouseButtonRelease:
            if (this->swallowed.testFlag(button)) {
                this->swallowed &= ~button;
            } else if (button == Qt::LeftButton && this->target->pointer_events()) {
                this->target->menu_click(at);
            }
            return true;
        case QEvent::MouseButtonDblClick:
        default:
            return true;
    }
}

void KeyFilter::dismiss_menu(Qt::MouseButton button) {
    this->swallowed |= button;
    // a press that began a click on the window doesn't finish it any more
    this->pressed = Qt::NoButton;
    this->input_drag = false;
    this->target->run_key(key_action{true, key_command::none});
}

bool KeyFilter::handle_release(QObject *watched, QEvent *event) {
    if (this->forwarding) {
        return false;
    }

    const QKeyEvent *key = static_cast<const QKeyEvent *>(event);
    if (key->isAutoRepeat()) {
        return watched == this->menu;
    }

    if (keys_release(&this->state, key_name_of(key->key())) == key_command::toggle_menu) {
        this->target->run_key(key_action{false, key_command::toggle_menu});
        return true;
    }

    return watched == this->menu;
}
