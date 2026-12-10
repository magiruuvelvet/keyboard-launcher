#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

// connects a text input's edits to the host without a QML signal handler
class QueryBinder : public QObject {
    Q_OBJECT
    QML_ELEMENT

    // any object with a text property and textChanged signal, plus cursorPosition
    Q_PROPERTY(QObject *target READ target WRITE set_target NOTIFY target_changed)

    QObject *bound = nullptr;
    QMetaObject::Connection connection;

public:
    explicit QueryBinder(QObject *parent = nullptr);

    QObject *target() const;
    void set_target(QObject *target);

    // replaces the target's text with the cursor at the end
    void replace(const QString &text);

    // inserts text at the target's cursor, through its insert(int, string) method
    void insert(const QString &text);

    QueryBinder(const QueryBinder &) = delete;
    QueryBinder &operator=(const QueryBinder &) = delete;

signals:
    void target_changed();
    void edited(const QString &text);

private slots:
    void forward_edit();
};
