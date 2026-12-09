#pragma once

#include "core/results.h"
#include "core/types.h"

#include <QAbstractListModel>
#include <QHash>
#include <QString>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <span>
#include <vector>

class Theme;

// the action menu's rows: one per action of the item it opened for, one of them highlighted
class MenuModel final : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("created by the host")

    struct entry final {
        QString label;
        QString kind;
    };

    const Theme *theme;
    std::vector<entry> entries;
    u32 highlight = 0;

    void row_changed(u32 row);

public:
    enum {
        ROLE_LABEL = Qt::UserRole + 1,
        ROLE_KIND,
        ROLE_BACKGROUND,
        ROLE_KIND_COLOR,
    };

    explicit MenuModel(const Theme *theme, QObject *parent = nullptr);

    // rows for these actions with the first one highlighted, or none
    void fill(std::span<const result_action> actions);
    void clear();

    // moves the highlight by one row, stopping at either end
    void move(bool down);
    u32 highlighted() const;

    // the frame, without the shadow margin
    int frame_height() const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    MenuModel(const MenuModel &) = delete;
    MenuModel &operator=(const MenuModel &) = delete;
};
