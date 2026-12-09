#include "ui/menu_model.h"

#include "ui/text.h"
#include "ui/theme.h"

#include <QColor>

namespace {

// window texts
QString kind_label(action_kind kind) {
    switch (kind) {
        case action_kind::spawn:
            return QStringLiteral("spawn");
        case action_kind::open:
            return QStringLiteral("open");
        case action_kind::copy:
            return QStringLiteral("copy");
        case action_kind::set_query:
            return QStringLiteral("query");
        case action_kind::invoke:
            return QStringLiteral("plugin");
        default:
            return QString{};
    }
}

} // namespace

MenuModel::MenuModel(const Theme *theme, QObject *parent) : QAbstractListModel(parent), theme(theme) {}

void MenuModel::fill(std::span<const result_action> actions) {
    this->beginResetModel();
    this->entries.clear();
    this->entries.reserve(actions.size());
    for (const result_action &action : actions) {
        this->entries.push_back(entry{ui_qstring(action.label), kind_label(action.kind)});
    }
    this->highlight = 0;
    this->endResetModel();
}

void MenuModel::clear() {
    this->fill({});
}

void MenuModel::move(bool down) {
    const u32 count = static_cast<u32>(this->entries.size());
    const u32 old = this->highlight;
    if (down && old + 1 < count) {
        this->highlight = old + 1;
    } else if (!down && old > 0) {
        this->highlight = old - 1;
    } else {
        return;
    }
    this->row_changed(old);
    this->row_changed(this->highlight);
}

u32 MenuModel::highlighted() const {
    return this->highlight;
}

int MenuModel::frame_height() const {
    const Theme &t = *this->theme;
    return 2 * t.border_width + 2 * t.menu_padding_v + static_cast<int>(this->entries.size()) * t.menu_row_height;
}

void MenuModel::row_changed(u32 row) {
    const QModelIndex at = this->index(static_cast<int>(row));
    emit this->dataChanged(at, at);
}

int MenuModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(this->entries.size());
}

QVariant MenuModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || static_cast<std::size_t>(index.row()) >= this->entries.size()) {
        return QVariant{};
    }
    const u32 at = static_cast<u32>(index.row());
    const bool highlighted = at == this->highlight;
    const Theme &t = *this->theme;
    switch (role) {
        case ROLE_LABEL:
            return this->entries[at].label;
        case ROLE_KIND:
            return this->entries[at].kind;
        case ROLE_BACKGROUND:
            return highlighted ? t.bg_selected : QColor{Qt::transparent};
        case ROLE_KIND_COLOR:
            return highlighted ? t.fg : t.fg_dim;
        default:
            return QVariant{};
    }
}

QHash<int, QByteArray> MenuModel::roleNames() const {
    return {
        {ROLE_LABEL, "label"},
        {ROLE_KIND, "kind"},
        {ROLE_BACKGROUND, "background"},
        {ROLE_KIND_COLOR, "kind_color"},
    };
}
