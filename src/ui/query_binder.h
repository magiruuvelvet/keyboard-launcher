#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

// connects a text input's edits to the host without a QML signal handler, and carries the prompt
// mode the input binds its echo mode, placeholder and length limit to
class QueryBinder : public QObject {
    Q_OBJECT
    QML_ELEMENT

    // any object with a text property and textChanged signal, plus cursorPosition
    Q_PROPERTY(QObject *target READ target WRITE set_target NOTIFY target_changed)
    Q_PROPERTY(bool prompting READ prompting NOTIFY prompt_changed)
    // the prompt text, empty outside prompt mode
    Q_PROPERTY(QString placeholder READ placeholder NOTIFY prompt_changed)
    // in UTF-16 code units, as TextInput.maximumLength counts
    Q_PROPERTY(int max_length READ max_length NOTIFY prompt_changed)

    QObject *bound = nullptr;
    QMetaObject::Connection connection;
    bool prompt = false;
    QString prompt_text;

public:
    explicit QueryBinder(QObject *parent = nullptr);

    QObject *target() const;
    void set_target(QObject *target);

    bool prompting() const;
    QString placeholder() const;
    int max_length() const;

    // enters prompt mode with placeholder as the prompt text, or leaves it
    void set_prompt(bool prompting, const QString &placeholder);

    // replaces the target's text with the cursor at the end
    void replace(const QString &text);

    // inserts text at the target's cursor, through its insert(int, string) method
    void insert(const QString &text);

    QueryBinder(const QueryBinder &) = delete;
    QueryBinder &operator=(const QueryBinder &) = delete;

signals:
    void target_changed();
    void prompt_changed();
    void edited(const QString &text);

private slots:
    void forward_edit();
};
