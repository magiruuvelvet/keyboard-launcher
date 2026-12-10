#include "ui/query_binder.h"

#include <QMetaMethod>
#include <QMetaObject>
#include <QVariant>

QueryBinder::QueryBinder(QObject *parent) : QObject(parent) {}

QObject *QueryBinder::target() const {
    return this->bound;
}

void QueryBinder::set_target(QObject *target) {
    if (target == this->bound) {
        return;
    }
    QObject::disconnect(this->connection);
    this->bound = target;
    if (target != nullptr) {
        const QMetaObject *source = target->metaObject();
        const int signal = source->indexOfSignal("textChanged()");
        const int slot = this->metaObject()->indexOfSlot("forward_edit()");
        if (signal >= 0 && slot >= 0) {
            this->connection = QObject::connect(target, source->method(signal), this, this->metaObject()->method(slot));
        }
    }
    emit this->target_changed();
}

void QueryBinder::replace(const QString &text) {
    if (this->bound == nullptr) {
        return;
    }
    this->bound->setProperty("text", text);
    this->bound->setProperty("cursorPosition", static_cast<int>(text.size()));
}

void QueryBinder::insert(const QString &text) {
    if (this->bound == nullptr || text.isEmpty()) {
        return;
    }
    const int at = this->bound->property("cursorPosition").toInt();
    QMetaObject::invokeMethod(this->bound, "insert", Q_ARG(int, at), Q_ARG(QString, text));
}

void QueryBinder::forward_edit() {
    emit this->edited(this->bound->property("text").toString());
}
