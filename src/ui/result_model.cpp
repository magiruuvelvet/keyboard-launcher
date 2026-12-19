#include "ui/result_model.h"

#include "core/diagnostics.h"
#include "core/host.h"
#include "core/results.h"
#include "ui/image_provider.h"
#include "ui/text.h"
#include "ui/theme.h"

#include <QByteArray>
#include <QColor>
#include <QList>
#include <QString>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

// source texts of window texts, translated on every use
constexpr std::string_view KEY_ENTER = "Enter";
constexpr std::string_view KEY_TAB = "Tab";
constexpr std::string_view KEY_ALT = "Alt";
constexpr std::string_view KEY_MENU = "Menu";
constexpr std::string_view KEY_ESC = "Esc";
constexpr std::string_view LABEL_COMPLETE = "complete";
constexpr std::string_view LABEL_RERUN = "re-run";
constexpr std::string_view LABEL_ACTIONS = "actions";
constexpr std::string_view LABEL_HIDE = "hide";
constexpr std::string_view LABEL_RUN_ACTION = "run action";
constexpr std::string_view LABEL_CLOSE_MENU = "close menu";
constexpr std::string_view LABEL_SUBMIT = "submit";
constexpr std::string_view LABEL_CANCEL = "cancel";

const QString KEY_SEPARATOR = QStringLiteral("/");

QString key_name(std::string_view key) {
    return ui_text("key", key);
}

QString kind_name(row_kind kind) {
    switch (kind) {
        case row_kind::header:
            return QStringLiteral("header");
        case row_kind::diagnostic:
            return QStringLiteral("diagnostic");
        case row_kind::list_item:
            return QStringLiteral("list");
        case row_kind::grid_row:
            return QStringLiteral("grid");
        default:
            return QString{};
    }
}

// keys separated by KEY_SEPARATOR, then the label as given
footer_hint hint_text(std::initializer_list<std::string_view> keys, const QString &label) {
    footer_hint out;
    for (const std::string_view key : keys) {
        if (!out.keys.isEmpty()) {
            out.keys.push_back(footer_part{KEY_SEPARATOR, false});
        }
        out.keys.push_back(footer_part{key_name(key), true});
    }
    out.label = label;
    return out;
}

footer_hint hint(std::initializer_list<std::string_view> keys, std::string_view label) {
    return hint_text(keys, ui_text("footer", label));
}

// nullptr when the host no longer has it, which a row can briefly outlive
const result_item *item_at(const host *h, u32 instance, u32 item) {
    if (h == nullptr || instance >= host_instance_count(h)) {
        return nullptr;
    }
    const section &s = host_section(h, instance);
    return item < s.items.size() ? &s.items[item] : nullptr;
}

const std::string *diagnostic_at(const host *h, u32 instance, u32 index) {
    if (h == nullptr) {
        return nullptr;
    }
    if (instance == ROWS_HOST) {
        const std::span<const std::string> diagnostics = host_diagnostics(h);
        return index < diagnostics.size() ? &diagnostics[index] : nullptr;
    }
    if (instance >= host_instance_count(h)) {
        return nullptr;
    }
    const section &s = host_section(h, instance);
    return index < s.diagnostics.size() ? &s.diagnostics[index] : nullptr;
}

} // namespace

ResultModel::ResultModel(const Theme *theme, ImageCache *images, QObject *parent)
    : QAbstractListModel(parent),
      theme(theme),
      images(images) {
    QObject::connect(this->images, &ImageCache::images_ready, this, [this] {
        this->images_ready();
    });
    QObject::connect(this->images, &ImageCache::cleared, this, [this] {
        this->all_rows_changed();
    });
}

void ResultModel::reset(const host *h, int width, int max_height) {
    const Theme &t = *this->theme;
    this->beginResetModel();
    this->h = h;
    this->width = width;
    this->max_height = max_height;

    const int inner = std::max(width - 2 * t.border_width - 2 * t.grid_margin, 0);
    this->columns =
        rows_grid_columns(static_cast<u32>(inner), static_cast<u32>(t.cell_min_width), static_cast<u32>(t.grid_gap));
    const int cols = static_cast<int>(this->columns);
    this->cell_width = std::max((inner - (cols - 1) * t.grid_gap) / cols, 0);
    this->thumb_height = std::max(this->cell_width - 2 * t.cell_padding, 0) * 9 / 16;
    this->cell_height = this->thumb_height + t.cell_text_height;

    this->take_selection();
    this->build(&this->rows, &this->heights);
    this->endResetModel();
    this->images->set_thumb_size(std::max(this->cell_width - 2 * t.cell_padding, 0), this->thumb_height);

    this->refresh_footer();
    this->refresh_layout();
}

void ResultModel::build(std::vector<result_row> *next, std::vector<int> *next_heights) const {
    next->clear();
    next_heights->clear();
    if (this->h == nullptr) {
        return;
    }

    u32 prompt_instance = 0;
    std::string_view prompt_text;
    if (host_prompt(this->h, &prompt_instance, &prompt_text)) {
        // the owning section's header alone
        next->push_back(result_row{row_kind::header, prompt_instance, 0, 1});
    } else {
        std::vector<const section *> sections;
        const u32 count = host_instance_count(this->h);
        sections.reserve(count);
        for (u32 i = 0; i < count; ++i) {
            sections.push_back(&host_section(this->h, i));
        }
        rows_build(host_diagnostics(this->h), sections, this->columns, next);
    }

    const Theme &t = *this->theme;
    next_heights->reserve(next->size());
    for (const result_row &row : *next) {
        int height = 0;
        switch (row.kind) {
            case row_kind::header:
                height = t.header_height;
                break;
            case row_kind::diagnostic: {
                const std::string *text = diagnostic_at(this->h, row.instance, row.index);
                height = this->diagnostic_height(text != nullptr ? ui_qstring(*text) : QString{});
                break;
            }
            case row_kind::list_item:
                height = t.list_row_height;
                break;
            case row_kind::grid_row:
                height = this->cell_height + t.grid_gap;
                break;
            default:
                break;
        }
        next_heights->push_back(height);
    }
}

// replaces the rows that differ between the common prefix and suffix, which keeps the view's
// items and scroll position for everything else
void ResultModel::apply(std::vector<result_row> next, std::vector<int> next_heights) {
    const std::size_t old_count = this->rows.size();
    const std::size_t new_count = next.size();
    const auto same = [&](std::size_t a, std::size_t b) {
        return this->rows[a] == next[b] && this->heights[a] == next_heights[b];
    };

    std::size_t prefix = 0;
    while (prefix < old_count && prefix < new_count && same(prefix, prefix)) {
        ++prefix;
    }
    std::size_t suffix = 0;
    while (suffix < old_count - prefix &&
           suffix < new_count - prefix &&
           same(old_count - 1 - suffix, new_count - 1 - suffix)) {
        ++suffix;
    }

    const std::size_t old_middle = old_count - prefix - suffix;
    const std::size_t new_middle = new_count - prefix - suffix;
    const std::size_t common = std::min(old_middle, new_middle);

    for (std::size_t i = prefix; i < prefix + common; ++i) {
        this->rows[i] = next[i];
        this->heights[i] = next_heights[i];
    }
    if (common > 0) {
        emit this->dataChanged(
            this->index(static_cast<int>(prefix)), this->index(static_cast<int>(prefix + common - 1)));
    }

    const std::size_t at = prefix + common;
    if (new_middle > common) {
        const std::size_t added = new_middle - common;
        this->beginInsertRows(QModelIndex{}, static_cast<int>(at), static_cast<int>(at + added - 1));
        this->rows.insert(this->rows.begin() + at, next.begin() + at, next.begin() + at + added);
        this->heights.insert(this->heights.begin() + at, next_heights.begin() + at, next_heights.begin() + at + added);
        this->endInsertRows();
    } else if (old_middle > common) {
        const std::size_t removed = old_middle - common;
        this->beginRemoveRows(QModelIndex{}, static_cast<int>(at), static_cast<int>(at + removed - 1));
        this->rows.erase(this->rows.begin() + at, this->rows.begin() + at + removed);
        this->heights.erase(this->heights.begin() + at, this->heights.begin() + at + removed);
        this->endRemoveRows();
    }
}

void ResultModel::update() {
    const selection old = this->take_selection();
    std::vector<result_row> next;
    std::vector<int> next_heights;
    this->build(&next, &next_heights);
    this->apply(std::move(next), std::move(next_heights));
    this->repaint_selection(old);
    this->refresh_footer();
    this->refresh_layout();
}

void ResultModel::update_host_diagnostics() {
    this->update();
    // a replacement with the same count keeps the rows, but not their text
    for (u32 i = 0; i < this->rows.size() && this->rows[i].instance == ROWS_HOST; ++i) {
        this->row_changed(i);
    }
}

void ResultModel::update_images(u32 instance, std::span<const u32> items) {
    for (const u32 item : items) {
        selection at;
        at.active = true;
        at.instance = instance;
        at.item = item;
        u32 row = 0;
        if (rows_find_selected(this->rows, at, &row)) {
            this->row_changed(row);
        }
    }
}

void ResultModel::row_changed(u32 row) {
    const QModelIndex at = this->index(static_cast<int>(row));
    emit this->dataChanged(at, at);
}

void ResultModel::all_rows_changed() {
    if (!this->rows.empty()) {
        emit this->dataChanged(this->index(0), this->index(static_cast<int>(this->rows.size() - 1)));
    }
}

// the rows showing a fallback for a now decoded image
void ResultModel::images_ready() {
    const std::vector<std::string> list = this->images->take_ready();
    const std::unordered_set<std::string_view> ready{list.begin(), list.end()};
    for (u32 at = 0; at < this->rows.size(); ++at) {
        const result_row &row = this->rows[at];
        if (row.kind != row_kind::list_item && row.kind != row_kind::grid_row) {
            continue;
        }
        for (u32 i = row.index; i - row.index < row.count; ++i) {
            const result_item *item = item_at(this->h, row.instance, i);
            if (item != nullptr && item->image.kind == image_kind::file && ready.contains(item->image.ref)) {
                this->row_changed(at);
                break;
            }
        }
    }
}

// taken before rows change, which lets inserted rows render the new selection right away
selection ResultModel::take_selection() {
    const selection old = this->shown_selection;
    this->shown_selection = selection{};
    if (this->h != nullptr) {
        const selection &s = host_selection(this->h);
        this->shown_selection.active = s.active;
        this->shown_selection.instance = s.instance;
        this->shown_selection.item = s.item;
    }
    return old;
}

// the row that showed the old selection is found by item, since rows above it may have changed
void ResultModel::repaint_selection(const selection &old) {
    if (selection_same_position(old, this->shown_selection)) {
        return;
    }
    u32 row = 0;
    if (rows_find_selected(this->rows, old, &row)) {
        this->row_changed(row);
    }
    if (rows_find_selected(this->rows, this->shown_selection, &row)) {
        this->row_changed(row);
    }
}

void ResultModel::refresh_footer() {
    const selection &s = this->shown_selection;
    QList<footer_hint> next;
    u32 prompt_instance = 0;
    std::string_view prompt_text;
    if (this->h != nullptr && host_prompt(this->h, &prompt_instance, &prompt_text)) {
        next.push_back(hint({KEY_ENTER}, LABEL_SUBMIT));
        next.push_back(hint({KEY_ESC}, LABEL_CANCEL));
    } else if (this->menu_open) {
        next.push_back(hint({KEY_ENTER}, LABEL_RUN_ACTION));
        next.push_back(hint({KEY_ALT, KEY_MENU, KEY_ESC}, LABEL_CLOSE_MENU));
    } else if (!this->rows.empty()) {
        const result_item *item = s.active ? item_at(this->h, s.instance, s.item) : nullptr;
        if (item != nullptr && !item->actions.empty()) {
            next.push_back(hint_text({KEY_ENTER}, ui_qstring(item->actions.front().label)));
        }
        if (item != nullptr && !item->completion.empty()) {
            // grid cells have no room for the completion that list rows show
            row_place place;
            const bool grid = this->selected_place(&place) && place.grid;
            if (grid && this->completes_to_query(*item)) {
                next.push_back(hint({KEY_TAB}, LABEL_RERUN));
            } else {
                footer_hint tab = hint({KEY_TAB}, LABEL_COMPLETE);
                if (grid) {
                    tab.detail = ui_qstring(item->completion);
                    tab.has_detail = true;
                    tab.detail_width = this->footer_text_width(tab.detail);
                }
                next.push_back(std::move(tab));
            }
        }
        if (item != nullptr && item->actions.size() > 1) {
            next.push_back(hint({KEY_ALT, KEY_MENU}, LABEL_ACTIONS));
        }
        next.push_back(hint({KEY_ESC}, LABEL_HIDE));
    }
    if (next != this->hints) {
        this->hints = std::move(next);
        emit this->footer_changed();
    }
}

void ResultModel::refresh_layout() {
    const Theme &t = *this->theme;
    int content = 0;
    if (!this->rows.empty()) {
        content = 2 * t.results_padding;
        for (const int height : this->heights) {
            content += height;
        }
    }
    const int room = std::max(
        this->max_height - 2 * t.border_width - t.input_height - this->separator_height() - this->legend_height(), 0);
    // the block grows the window, and only a window at its cap takes the block's room from the
    // result area
    const int detail = this->rows.empty() ? 0 : std::min(this->detail_wanted, room);
    const int viewport = std::min(content, room - detail);
    if (content != this->content_height || viewport != this->viewport || detail != this->detail) {
        this->content_height = content;
        this->viewport = viewport;
        this->detail = detail;
        emit this->layout_changed();
    }
    this->refresh_scroll_thumb();
}

int ResultModel::legend_height() const {
    return this->rows.empty() ? 0 : this->theme->footer_height;
}

void ResultModel::set_detail_height(int height) {
    this->detail_wanted = std::max(height, 0);
    this->refresh_layout();
}

// the exact content height decides whether the thumb shows, the view's extents where it sits:
// the view clamps its scrolling to them, which keeps the thumb on the track's ends at the ends
void ResultModel::refresh_scroll_thumb() {
    const Theme &t = *this->theme;
    const f64 content = this->view_extent + 2 * t.results_padding;
    const f64 offset = this->scroll_y - this->view_origin + t.results_padding;
    const s32 track = this->viewport - 2 * t.scroll_track_inset;

    rows_thumb next;
    const bool shown = this->content_height > this->viewport &&
                       rows_scroll_thumb(content, this->viewport, offset, track, t.scroll_thumb_min, &next);
    if (!shown) {
        next = rows_thumb{};
    }
    if (shown != this->scroll_thumb_shown || next != this->scroll_thumb) {
        this->scroll_thumb_shown = shown;
        this->scroll_thumb = next;
        emit this->scroll_thumb_changed();
    }
}

bool ResultModel::row_selected(const result_row &row, u32 item) const {
    const selection &s = this->shown_selection;
    return s.active && s.instance == row.instance && item == s.item;
}

// a list row's text beside Tab: "re-run" for a completion equal to the query, which the input
// already shows, the completion otherwise
QString ResultModel::list_hint(const result_item &item) const {
    return this->completes_to_query(item) ? ui_text("footer", LABEL_RERUN) : ui_qstring(item.completion);
}

bool ResultModel::completes_to_query(const result_item &item) const {
    return this->h != nullptr && item.completion == host_query(this->h);
}

// the completion's width on a list row, elided beyond half the room beside the icon, which leaves
// the other half and the key cap's to the title and subtitle
int ResultModel::list_hint_width(const QString &text) const {
    const Theme &t = *this->theme;
    const int room =
        this->width - 2 * t.border_width - 2 * t.row_margin - 2 * t.row_padding_h - t.icon_size - 2 * t.row_spacing;
    return std::min(this->footer_text_width(text), std::max(room / 2, 0));
}

void ResultModel::set_text_probes(QQuickItem *footer, QQuickItem *diagnostic) {
    this->footer_probe = footer;
    this->diagnostic_probe = diagnostic;
}

// a Text lays out as soon as its text or width changes, its implicit size reads back at once
int ResultModel::footer_text_width(const QString &text) const {
    if (this->footer_probe == nullptr) {
        return 0;
    }
    this->footer_probe->setProperty("text", text);
    return static_cast<int>(std::ceil(this->footer_probe->implicitWidth()));
}

int ResultModel::diagnostic_height(const QString &text) const {
    const Theme &t = *this->theme;
    int lines = 0;
    if (this->diagnostic_probe != nullptr) {
        // mirrors the row layout of diagnostic_row.qml
        const int text_width = this->width -
                               2 * t.border_width -
                               2 * t.row_margin -
                               t.diagnostic_bar -
                               t.diagnostic_padding_left -
                               t.diagnostic_padding_right;
        this->diagnostic_probe->setWidth(std::max(text_width, 1));
        this->diagnostic_probe->setProperty("text", text);
        lines = static_cast<int>(std::ceil(this->diagnostic_probe->implicitHeight()));
    }
    return lines + 2 * t.diagnostic_padding_v + t.diagnostic_gap;
}

QList<grid_cell> ResultModel::cells(const result_row &row) const {
    QList<grid_cell> list;
    for (u32 i = row.index; i < row.index + row.count; ++i) {
        const result_item *item = item_at(this->h, row.instance, i);
        if (item == nullptr) {
            break;
        }
        const image_view view = this->images->lookup(item->image, image_place::grid);
        const bool selected = this->row_selected(row, i);
        list.push_back(
            grid_cell{
                .title = ui_qstring(item->title),
                .subtitle = ui_qstring(item->subtitle),
                .has_subtitle = !item->subtitle.empty(),
                .image = view.source,
                .image_width = view.width,
                .image_height = view.height,
                .background = selected ? this->theme->bg_selected : QColor{Qt::transparent},
                .opacity = this->opacity(selected),
                .border_width = item->highlight ? this->theme->highlight_border : 0,
            });
    }
    return list;
}

qreal ResultModel::opacity(bool selected) const {
    return this->menu_open && !selected ? this->theme->dim_opacity : 1.0;
}

void ResultModel::set_menu_open(bool open) {
    if (open == this->menu_open) {
        return;
    }
    this->menu_open = open;
    this->all_rows_changed();
    this->refresh_footer();
}

void ResultModel::visible_items(u32 instance, f64 top, f64 bottom, std::vector<u32> *out) const {
    rows_visible_items(this->rows, this->heights, top, bottom, instance, out);
}

bool ResultModel::selected_place(row_place *out) const {
    u32 row = 0;
    if (!rows_find_selected(this->rows, this->shown_selection, &row)) {
        return false;
    }
    const result_row &found = this->rows[row];
    out->row = row;
    out->header = row;
    while (out->header > 0 && this->rows[out->header].kind != row_kind::header) {
        --out->header;
    }
    out->grid = found.kind == row_kind::grid_row;
    out->first = found.index == 0;
    out->column = this->shown_selection.item - found.index;
    return true;
}

bool ResultModel::hit_item(u32 row, qreal x, qreal y, qreal width, u32 *instance, u32 *item) const {
    if (row >= this->rows.size()) {
        return false;
    }
    const Theme &t = *this->theme;
    rows_hit_layout layout;
    layout.width = width;
    layout.height = this->heights[row];
    layout.list_margin = t.row_margin;
    layout.grid_margin = t.grid_margin;
    layout.cell_width = this->cell_width;
    layout.cell_height = this->cell_height;
    layout.grid_gap = t.grid_gap;

    const result_row &hit = this->rows[row];
    if (!rows_item_at(hit, layout, x, y, item)) {
        return false;
    }
    *instance = hit.instance;
    return true;
}

qreal ResultModel::content_y() const {
    return this->scroll_y;
}

void ResultModel::set_content_y(qreal y) {
    if (y != this->scroll_y) {
        this->scroll_y = y;
        this->refresh_scroll_thumb();
        emit this->content_y_changed();
    }
}

qreal ResultModel::view_origin_y() const {
    return this->view_origin;
}

void ResultModel::set_view_origin_y(qreal y) {
    if (y != this->view_origin) {
        this->view_origin = y;
        this->refresh_scroll_thumb();
    }
}

qreal ResultModel::view_content_height() const {
    return this->view_extent;
}

void ResultModel::set_view_content_height(qreal height) {
    if (height != this->view_extent) {
        this->view_extent = height;
        this->refresh_scroll_thumb();
    }
}

bool ResultModel::scroll_thumb_visible() const {
    return this->scroll_thumb_shown;
}

int ResultModel::scroll_thumb_y() const {
    return this->theme->scroll_track_inset + this->scroll_thumb.y;
}

int ResultModel::scroll_thumb_height() const {
    return this->scroll_thumb.length;
}

int ResultModel::grid_cell_width() const {
    return this->cell_width;
}

u32 ResultModel::grid_columns() const {
    return this->columns;
}

int ResultModel::window_height() const {
    const Theme &t = *this->theme;
    return 2 * t.shadow_margin +
           2 * t.border_width +
           t.input_height +
           this->separator_height() +
           this->viewport +
           this->footer_height();
}

int ResultModel::separator_height() const {
    return this->rows.empty() ? 0 : this->theme->border_width;
}

int ResultModel::viewport_height() const {
    return this->viewport;
}

int ResultModel::footer_height() const {
    return this->legend_height() + this->detail;
}

int ResultModel::detail_height() const {
    return this->detail;
}

QList<footer_hint> ResultModel::footer() const {
    return this->hints;
}

int ResultModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(this->rows.size());
}

QVariant ResultModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || static_cast<std::size_t>(index.row()) >= this->rows.size()) {
        return QVariant{};
    }
    const u32 at = static_cast<u32>(index.row());
    const result_row &row = this->rows[at];
    const Theme &t = *this->theme;
    const result_item *item = row.kind == row_kind::list_item ? item_at(this->h, row.instance, row.index) : nullptr;
    const bool selected = item != nullptr && this->row_selected(row, row.index);

    switch (role) {
        case ROLE_KIND:
            return kind_name(row.kind);
        case ROLE_ROW_HEIGHT:
            return this->heights[at];
        case ROLE_TEXT:
            if (row.kind == row_kind::header) {
                if (row.instance == ROWS_HOST) {
                    const auto count = static_cast<u32>(this->h != nullptr ? host_diagnostics(this->h).size() : 0);
                    return ui_qstring(diagnostics_header(count));
                }
                if (this->h != nullptr && row.instance < host_instance_count(this->h)) {
                    return ui_qstring(host_instance_title(this->h, row.instance));
                }
            } else if (row.kind == row_kind::diagnostic) {
                const std::string *text = diagnostic_at(this->h, row.instance, row.index);
                if (text != nullptr) {
                    return ui_qstring(*text);
                }
            }
            return QString{};
        case ROLE_TEXT_COLOR:
            return row.instance == ROWS_HOST ? t.fg_problem : t.fg_header;
        case ROLE_TITLE:
            return item != nullptr ? ui_qstring(item->title) : QString{};
        case ROLE_SUBTITLE:
            return item != nullptr ? ui_qstring(item->subtitle) : QString{};
        case ROLE_HAS_SUBTITLE:
            return item != nullptr && !item->subtitle.empty();
        case ROLE_BACKGROUND:
            return selected ? t.bg_selected : QColor{Qt::transparent};
        case ROLE_HINT:
            return selected ? this->list_hint(*item) : QString{};
        case ROLE_HINT_KEY:
            return key_name(KEY_TAB);
        case ROLE_HAS_HINT:
            return selected && !item->completion.empty();
        case ROLE_HINT_WIDTH:
            return selected && !item->completion.empty() ? this->list_hint_width(this->list_hint(*item)) : 0;
        case ROLE_HINT_COLOR:
            // muted like the footer's labels, a completion is item text
            return item != nullptr && this->completes_to_query(*item) ? t.fg_dim : t.fg;
        case ROLE_CELLS:
            return QVariant::fromValue(row.kind == row_kind::grid_row ? this->cells(row) : QList<grid_cell>{});
        case ROLE_CELL_WIDTH:
            return this->cell_width;
        case ROLE_CELL_HEIGHT:
            return this->cell_height;
        case ROLE_THUMB_HEIGHT:
            return this->thumb_height;
        case ROLE_OPACITY:
            // a grid row dims per cell
            return row.kind == row_kind::grid_row ? 1.0 : this->opacity(selected);
        case ROLE_IMAGE:
            return item != nullptr ? this->images->lookup(item->image, image_place::list).source : QString{};
        case ROLE_IMAGE_WIDTH:
            return item != nullptr ? this->images->lookup(item->image, image_place::list).width : 0;
        case ROLE_IMAGE_HEIGHT:
            return item != nullptr ? this->images->lookup(item->image, image_place::list).height : 0;
        case ROLE_HIGHLIGHTED:
            return item != nullptr && item->highlight;
        default:
            return QVariant{};
    }
}

QHash<int, QByteArray> ResultModel::roleNames() const {
    return {
        {ROLE_KIND, "kind"},
        {ROLE_ROW_HEIGHT, "row_height"},
        {ROLE_TEXT, "text"},
        {ROLE_TEXT_COLOR, "text_color"},
        {ROLE_TITLE, "title"},
        {ROLE_SUBTITLE, "subtitle"},
        {ROLE_HAS_SUBTITLE, "has_subtitle"},
        {ROLE_BACKGROUND, "background"},
        {ROLE_HINT, "hint"},
        {ROLE_HINT_KEY, "hint_key"},
        {ROLE_HAS_HINT, "has_hint"},
        {ROLE_HINT_WIDTH, "hint_width"},
        {ROLE_HINT_COLOR, "hint_color"},
        {ROLE_CELLS, "cells"},
        {ROLE_CELL_WIDTH, "cell_width"},
        {ROLE_CELL_HEIGHT, "cell_height"},
        {ROLE_THUMB_HEIGHT, "thumb_height"},
        {ROLE_OPACITY, "row_opacity"},
        {ROLE_IMAGE, "image"},
        {ROLE_IMAGE_WIDTH, "image_width"},
        {ROLE_IMAGE_HEIGHT, "image_height"},
        {ROLE_HIGHLIGHTED, "highlighted"},
    };
}
