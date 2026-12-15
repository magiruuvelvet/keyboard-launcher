#include "ui/query_binder.h"

#include "core/plugin_abi.h"

#include <QMetaMethod>
#include <QMetaObject>
#include <QVariant>

namespace {

constexpr int QUERY_MAX_LENGTH = 32767;

} // namespace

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

bool QueryBinder::prompting() const {
    return this->prompt;
}

QString QueryBinder::placeholder() const {
    return this->prompt_text;
}

// a UTF-16 code unit takes at most 3 UTF-8 bytes, which keeps prompt input within the host's byte
// limit. the query keeps TextInput's default
int QueryBinder::max_length() const {
    return this->prompt ? static_cast<int>(KBL_MAX_STR_LEN / 3) : QUERY_MAX_LENGTH;
}

void QueryBinder::set_prompt(bool prompting, const QString &placeholder) {
    const QString text = prompting ? placeholder : QString{};
    if (prompting == this->prompt && text == this->prompt_text) {
        return;
    }
    this->prompt = prompting;
    this->prompt_text = text;
    emit this->prompt_changed();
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
