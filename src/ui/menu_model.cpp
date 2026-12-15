#include "ui/menu_model.h"

#include "ui/text.h"
#include "ui/theme.h"

#include <QColor>

#include <cmath>
#include <string_view>

namespace {

std::string_view kind_source(action_kind kind) {
    switch (kind) {
        case action_kind::spawn:
            return "spawn";
        case action_kind::open:
            return "open";
        case action_kind::copy:
            return "copy";
        case action_kind::set_query:
            return "query";
        case action_kind::invoke:
            return "plugin";
        case action_kind::prompt:
            return "prompt";
        default:
            return {};
    }
}

QString kind_label(action_kind kind) {
    return ui_text("action kind", kind_source(kind));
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
    const u32 old = this->highlight;
    if (down) {
        this->set_highlight(old + 1);
    } else if (old > 0) {
        this->set_highlight(old - 1);
    }
}

void MenuModel::set_highlight(u32 row) {
    const u32 old = this->highlight;
    if (row == old || row >= this->entries.size()) {
        return;
    }
    this->highlight = row;
    this->row_changed(old);
    this->row_changed(row);
}

u32 MenuModel::highlighted() const {
    return this->highlight;
}

bool MenuModel::row_at(qreal x, qreal y, qreal frame_width, u32 *out) const {
    const Theme &t = *this->theme;
    const qreal left = t.border_width + t.menu_row_margin;
    const qreal into = y - t.border_width - t.menu_padding_v;
    if (x < left || x >= frame_width - left || into < 0 || t.menu_row_height <= 0) {
        return false;
    }
    const qreal row = std::floor(into / t.menu_row_height);
    if (row >= static_cast<qreal>(this->entries.size())) {
        return false;
    }
    *out = static_cast<u32>(row);
    return true;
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
