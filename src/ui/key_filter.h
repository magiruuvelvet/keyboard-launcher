#pragma once

#include <QObject>

class QEvent;
class QWindow;

// handles every key event of the window before its items see it
class KeyFilter final : public QObject {
    QWindow *window;

public:
    explicit KeyFilter(QWindow *window);

    bool eventFilter(QObject *watched, QEvent *event) override;

    KeyFilter(const KeyFilter &) = delete;
    KeyFilter &operator=(const KeyFilter &) = delete;
};
