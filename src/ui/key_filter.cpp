#include "ui/key_filter.h"

#include <QEvent>
#include <QKeyEvent>
#include <QWindow>

KeyFilter::KeyFilter(QWindow *window) : window(window) {
    this->window->installEventFilter(this);
}

bool KeyFilter::eventFilter(QObject *watched, QEvent *event) {
    if (watched != this->window || event->type() != QEvent::KeyPress) {
        return false;
    }
    const QKeyEvent *key = static_cast<const QKeyEvent *>(event);
    if (key->key() == Qt::Key_Escape) {
        // the visibility report tells the host, like any hide it didn't ask for
        this->window->hide();
        return true;
    }
    return false;
}
