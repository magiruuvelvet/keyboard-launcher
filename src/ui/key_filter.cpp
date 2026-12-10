#include "ui/key_filter.h"

#include <QCoreApplication>
#include <QEvent>
#include <QKeyEvent>
#include <QPoint>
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

} // namespace

KeyFilter::KeyFilter(QWindow *window, QWindow *menu, KeyTarget *target) : window(window), menu(menu), target(target) {
    this->window->installEventFilter(this);
    if (this->menu != nullptr) {
        this->menu->installEventFilter(this);
    }
}

bool KeyFilter::eventFilter(QObject *watched, QEvent *event) {
    if (watched != this->window && (this->menu == nullptr || watched != this->menu)) {
        return false;
    }

    switch (event->type()) {
        case QEvent::KeyPress:
            return this->handle_press(watched, event);
        case QEvent::KeyRelease:
            return this->handle_release(watched, event);
        case QEvent::Wheel: {
            if (watched != this->window) {
                return false;
            }
            const QWheelEvent *wheel = static_cast<const QWheelEvent *>(event);
            this->target->wheel(wheel->angleDelta().y(), wheel->pixelDelta().y());
            return true;
        }
        case QEvent::MouseButtonPress:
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

    const key_action action = keys_press(&this->state, press, this->target->menu_shown());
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
