#include "ui/app.h"

#include "core/secret.h"
#include "ui/image_provider.h"
#include "ui/menu_model.h"
#include "ui/menu_place.h"
#include "ui/query_binder.h"
#include "ui/result_model.h"
#include "ui/text.h"
#include "ui/theme.h"

#include <QByteArray>
#include <QClipboard>
#include <QCoreApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QMetaEnum>
#include <QMetaObject>
#include <QPoint>
#include <QQuickItem>
#include <QRect>
#include <QRectF>
#include <QScreen>
#include <QSocketNotifier>
#include <QString>
#include <QStyleHints>
#include <QVariant>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <new>
#include <utility>
#include <vector>

namespace {

// the window extends past the visible frame by the shadow margin on every side. config caps the
// width at 2^31 - 1, the margin is small: the sum may still exceed int, which clamps it
int window_width(const config &cfg, const Theme &theme) {
    const s64 width = static_cast<s64>(cfg.window_width) + 2 * theme.shadow_margin;
    return width > 0x7fffffff ? 0x7fffffff : static_cast<int>(width);
}

// the frame centered on the pointer's screen, its top edge at a fraction of the available height
void place_window(QWindow *window, const config &cfg, const Theme &theme, int height) {
    QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }
    const int width = window_width(cfg, theme);
    if (screen == nullptr) {
        window->resize(width, height);
        return;
    }
    const QRect available = screen->availableGeometry();
    const int x = available.x() + (available.width() - width) / 2;
    const int y =
        available.y() + static_cast<int>(std::lround(cfg.window_top * available.height())) - theme.shadow_margin;
    window->setScreen(screen);
    window->setGeometry(x, y, width, height);
}

template<typename T>
T *window_part(const QWindow *window, const char *property) {
    return qobject_cast<T *>(window->property(property).value<QObject *>());
}

// the menu frame fits its widest row's texts unelided, within the theme's bounds. the repeater
// creates the rows as soon as the model resets, and a Text measures as soon as its text is set
int menu_frame_width(const QWindow *menu, const Theme &t) {
    const int max_width = std::max(t.menu_min_width, t.menu_max_width);
    QObject *rows = menu->property("row_items").value<QObject *>();
    if (rows == nullptr) {
        return max_width;
    }

    qreal texts = 0;
    const int count = rows->property("count").toInt();
    for (int i = 0; i < count; ++i) {
        QQuickItem *row = nullptr;
        if (QMetaObject::invokeMethod(rows, "itemAt", Q_RETURN_ARG(QQuickItem *, row), Q_ARG(int, i)) &&
            row != nullptr) {
            texts = std::max(texts, row->property("texts_width").toReal());
        }
    }

    // mirrors the row layout of action_menu.qml
    const int chrome = 2 * (t.border_width + t.menu_row_margin + t.menu_row_padding_h) + t.row_spacing;
    const qreal width = std::ceil(chrome + texts);
    return width >= max_width ? max_width : std::max(static_cast<int>(width), t.menu_min_width);
}

// ListView.Contain, or -1 for a view without it
int contain_mode(const QObject *view) {
    const QMetaObject *meta = view->metaObject();
    const int at = meta->indexOfEnumerator("PositionMode");
    return at < 0 ? -1 : meta->enumerator(at).keyToValue("Contain");
}

constexpr int LABEL_DELAY_MS = 400;

menu_rect to_menu_rect(const QRect &r) {
    return menu_rect{r.x(), r.y(), r.width(), r.height()};
}

// popup windows extend past their frame by the shadow margin on every side
void set_frame_geometry(QWindow *popup, const menu_rect &frame, int margin) {
    popup->setGeometry(frame.x - margin, frame.y - margin, frame.width + 2 * margin, frame.height + 2 * margin);
}

} // namespace

// Qt::Tool keeps the window out of taskbars and pagers.
// Qt::Popup makes the menu an override-redirect window on xcb that never takes X focus.
// Qt::ToolTip does the same for the label, which grabs nothing and passes pointer input through.
App::App(QWindow *window, const Theme *theme, ResultModel *model, MenuModel *menu_model, ImageCache *images)
    : window(window),
      theme(theme),
      model(model),
      menu_model(menu_model),
      images(images),
      binder(window_part<QueryBinder>(window, "query_binder")),
      menu(window_part<QWindow>(window, "action_menu")),
      // the full-text label is disabled in favor of the footer's block, kept for reconsideration
      // label(window_part<QWindow>(window, "full_text")),
      label(nullptr),
      list(window_part<QQuickItem>(window, "result_list")),
      footer_title(window_part<QQuickItem>(window, "footer_title")),
      footer_subtitle(window_part<QQuickItem>(window, "footer_subtitle")),
      key_filter(window, this->menu, this->label, this) {
    this->model->set_text_probes(
        window_part<QQuickItem>(window, "footer_probe"), window_part<QQuickItem>(window, "diagnostic_probe"));
    this->window->setTitle(QStringLiteral("keyboard-launcher"));
    this->window->setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);

    this->focus = QObject::connect(this->window, &QWindow::activeChanged, this->window, [this] {
        this->focus_changed();
    });

    this->layout = QObject::connect(this->model, &ResultModel::layout_changed, this->window, [this] {
        this->fit_height();
        this->follow_menu();
        this->follow_label();
    });

    // a scroll creates the delegate a selection change found missing
    this->scroll = QObject::connect(this->model, &ResultModel::content_y_changed, this->window, [this] {
        this->refresh_detail();
        this->follow_menu();
        this->follow_label();
    });

    this->images->follow_window(this->window);

    if (this->footer_title != nullptr && this->footer_subtitle != nullptr) {
        const auto fit = [this] {
            if (!this->detail_updating) {
                this->fit_detail();
            }
        };
        this->title_height = QObject::connect(this->footer_title, &QQuickItem::heightChanged, this->window, fit);
        this->subtitle_height = QObject::connect(this->footer_subtitle, &QQuickItem::heightChanged, this->window, fit);
    }

    // connections made with the timer as context end with it
    this->visible_timer.setSingleShot(true);
    this->visible_timer.setInterval(0);

    QTimer *timer = &this->visible_timer;
    QObject::connect(timer, &QTimer::timeout, timer, [this] {
        this->report_visible();
    });

    const auto schedule = [timer] {
        if (!timer->isActive()) {
            timer->start();
        }
    };

    QObject::connect(this->model, &ResultModel::layout_changed, timer, schedule);
    QObject::connect(this->model, &ResultModel::content_y_changed, timer, schedule);
    QObject::connect(this->model, &ResultModel::modelReset, timer, schedule);
    QObject::connect(this->model, &ResultModel::rowsInserted, timer, schedule);
    QObject::connect(this->model, &ResultModel::rowsRemoved, timer, schedule);
    QObject::connect(this->model, &ResultModel::dataChanged, timer, schedule);

    if (this->menu != nullptr) {
        this->menu->setFlags(Qt::Popup | Qt::FramelessWindowHint);
        this->menu->setTransientParent(this->window);

        // Qt closes a popup on a press outside it and when the application deactivates
        this->menu_visibility =
            QObject::connect(this->menu, &QWindow::visibleChanged, this->window, [this](bool shown) {
                if (!shown) {
                    this->close_menu();
                }
            });
    }

    if (this->label != nullptr) {
        this->label->setFlags(
            Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
        this->label->setTransientParent(this->window);
    }

    this->label_timer.setSingleShot(true);
    this->label_timer.setInterval(LABEL_DELAY_MS);
    // the full-text label is disabled in favor of the footer's block, kept for reconsideration
    // QObject::connect(&this->label_timer, &QTimer::timeout, &this->label_timer, [this] {
    //     this->show_label();
    // });

    this->hide_timer.setSingleShot(true);
    QObject::connect(&this->hide_timer, &QTimer::timeout, &this->hide_timer, [this] {
        this->hide_window();
    });

    this->focus_timer.setSingleShot(true);
    QObject::connect(&this->focus_timer, &QTimer::timeout, &this->focus_timer, [this] {
        if (this->hides_on_focus_loss() && !this->window->isActive() && this->window->isVisible()) {
            this->hide_window();
        }
    });
}

// the windows and the models outlive the app and may still signal as they go
App::~App() {
    QObject::disconnect(this->focus);
    QObject::disconnect(this->visibility);
    QObject::disconnect(this->layout);
    QObject::disconnect(this->scroll);
    QObject::disconnect(this->menu_visibility);
    QObject::disconnect(this->edits);
    QObject::disconnect(this->title_height);
    QObject::disconnect(this->subtitle_height);
}

bool App::start(host_params params, std::string *error) {
    params.sink = this;
    this->h = host_create(std::move(params), error);
    if (this->h == nullptr) {
        return false;
    }

    this->notifier.reset(new (std::nothrow) QSocketNotifier{host_wake_fd(this->h.get()), QSocketNotifier::Read});
    if (this->notifier == nullptr) {
        *error = "cannot watch the wake descriptor: out of memory";
        return false;
    }
    QObject::connect(this->notifier.get(), &QSocketNotifier::activated, [this] {
        host_on_wake(this->h.get());
    });

    this->visibility = QObject::connect(this->window, &QWindow::visibleChanged, this->window, [this](bool visible) {
        if (!visible) {
            this->close_menu();
        }
        // a shown window starts the delay for the item selected right away
        this->hide_label(visible);
        if (this->h != nullptr) {
            host_window_visible(this->h.get(), visible);
        }
    });

    if (this->binder != nullptr) {
        this->edits = QObject::connect(this->binder, &QueryBinder::edited, this->window, [this](const QString &text) {
            this->close_menu();
            this->hide_label(true);
            QByteArray utf8 = text.toUtf8();
            const std::string_view view{utf8.constData(), static_cast<std::size_t>(utf8.size())};
            if (this->prompting()) {
                host_prompt_input(this->h.get(), view);
                // the only owner of the converted copy, which the host never sees again
                secret_wipe(utf8.data(), static_cast<std::size_t>(utf8.size()));
            } else {
                host_set_query(this->h.get(), view);
            }
        });
    }

    this->reset_model();
    return true;
}

// sink calls made while host_create runs find no host yet. start resets the model afterwards
void App::reset_model() {
    if (this->h == nullptr) {
        return;
    }
    const config &cfg = host_config(this->h.get());
    // config caps both at 2^31 - 1
    this->model->reset(this->h.get(), static_cast<int>(cfg.window_width), static_cast<int>(cfg.window_max_height));
    this->fit_height();
    this->refresh_detail();
}

bool App::hides_on_focus_loss() const {
    return this->h == nullptr || host_config(this->h.get()).hide_on_focus_loss;
}

// some window managers briefly hand focus to an input method's window when a composition ends.
// a delayed hide waits for focus to come back instead of hiding the window under the user
void App::focus_changed() {
    if (this->window->isActive()) {
        this->focus_timer.stop();
        return;
    }
    if (!this->hides_on_focus_loss() || !this->window->isVisible() || this->focus_timer.isActive()) {
        return;
    }
    const u32 delay_ms = this->h != nullptr ? host_config(this->h.get()).hide_on_focus_loss_delay_ms : 0;
    if (delay_ms == 0) {
        this->hide_window();
        return;
    }
    // config caps it at 2^31 - 1
    this->focus_timer.start(static_cast<int>(delay_ms));
}

// the shown rows plus a margin of one viewport height above and below
void App::report_visible() {
    host *h = this->h.get();
    if (h == nullptr || !this->window->isVisible()) {
        return;
    }

    const f64 viewport = this->model->viewport_height();
    const f64 top = this->model->content_y();
    std::vector<u32> items;
    for (u32 i = 0; i < host_instance_count(h); ++i) {
        this->model->visible_items(i, top - viewport, top + 2 * viewport, &items);
        host_visible(h, i, items);
    }
}

// keeps the top edge where it is, the height follows the content. a hidden window keeps its size:
// on xcb, a resize right after the unmap races with the window manager releasing the window, which
// may then map it at its old size. window_show sizes it instead
void App::fit_height() {
    if (this->h == nullptr || !this->window->isVisible()) {
        return;
    }
    this->window->resize(window_width(host_config(this->h.get()), *this->theme), this->model->window_height());
}

// the visibility report tells the host, like any hide it didn't ask for.
// the popups go first, a popup must not outlive its parent's mapping.
void App::hide_window() {
    this->hide_after_copy = false;
    this->hide_timer.stop();
    this->focus_timer.stop();
    this->close_menu();
    this->hide_label(false);
    this->window->hide();
}

bool App::navigate(selection_move move) {
    if (this->h == nullptr || !host_navigate(this->h.get(), move, this->model->grid_columns())) {
        return false;
    }
    this->scroll_to_selection();
    return true;
}

// the section's header comes into view along with its first item
void App::scroll_to_selection() {
    row_place place;
    if (this->list == nullptr || !this->model->selected_place(&place)) {
        return;
    }

    const int mode = contain_mode(this->list);
    if (mode < 0) {
        return;
    }

    if (place.first) {
        QMetaObject::invokeMethod(
            this->list, "positionViewAtIndex", Q_ARG(int, static_cast<int>(place.header)), Q_ARG(int, mode));
    }

    QMetaObject::invokeMethod(
        this->list, "positionViewAtIndex", Q_ARG(int, static_cast<int>(place.row)), Q_ARG(int, mode));
}

void App::open_menu(const QPointF *pointer) {
    if (this->h == nullptr || this->menu == nullptr) {
        return;
    }

    const result_item *item = host_selected_item(this->h.get());
    if (item == nullptr || item->actions.empty()) {
        return;
    }

    this->hide_label(false);
    this->menu_model->fill(item->actions);
    this->menu_item = host_selection(this->h.get());
    this->menu_open = true;
    this->model->set_menu_open(true);

    this->menu_at_pointer = false;
    // a clicked item is in view already, scrolling would move it away from the pointer
    if (pointer != nullptr) {
        menu_anchor anchor;
        if (!this->selected_anchor(&anchor)) {
            this->close_menu();
            return;
        }
        const QPoint at = this->window->mapToGlobal(pointer->toPoint());
        this->menu_offset = QPoint{at.x() - anchor.item.x, at.y() - anchor.item.y};
        this->menu_at_pointer = true;
    } else {
        this->scroll_to_selection();
    }

    if (!this->place_menu()) {
        this->close_menu();
        return;
    }
    this->menu->show();
}

void App::close_menu() {
    if (!this->menu_open) {
        return;
    }

    // cleared first: hiding reports back through the visibility connection
    this->menu_open = false;
    if (this->menu != nullptr) {
        this->menu->hide();
    }

    this->menu_model->clear();
    this->model->set_menu_open(false);
    this->hide_label(true);
}

void App::run_menu_row(u32 row) {
    this->close_menu();
    if (this->h != nullptr) {
        host_activate(this->h.get(), row);
    }
}

QQuickItem *App::selected_row(row_place *place) {
    if (this->list == nullptr || !this->model->selected_place(place)) {
        return nullptr;
    }

    // the view lays out changed rows on polish, which may not have happened yet
    this->list->ensurePolished();
    QQuickItem *delegate = nullptr;
    const bool found = QMetaObject::invokeMethod(
        this->list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, delegate), Q_ARG(int, static_cast<int>(place->row)));
    return found ? delegate : nullptr;
}

bool App::selected_anchor(menu_anchor *out) {
    row_place place;
    const QQuickItem *delegate = this->selected_row(&place);
    if (delegate == nullptr) {
        return false;
    }

    const QRect row = delegate->mapRectToScene(QRectF{0, 0, delegate->width(), delegate->height()}).toRect();
    const QRect view = this->list->mapRectToScene(QRectF{0, 0, this->list->width(), this->list->height()}).toRect();
    if (!row.intersects(view)) {
        return false;
    }

    const Theme &t = *this->theme;
    const int margin = t.shadow_margin;
    const QPoint origin = this->window->mapToGlobal(QPoint{0, 0});
    const QRect item = row.translated(origin);

    menu_anchor &anchor = *out;
    anchor = menu_anchor{};
    anchor.grid = place.grid;
    if (place.grid) {
        const int cell = this->model->grid_cell_width();
        const int x = item.x() + t.grid_margin + static_cast<int>(place.column) * (cell + t.grid_gap);
        anchor.item = menu_rect{x, item.y(), cell, item.height() - t.grid_gap};
        anchor.gap = t.menu_gap;
    } else {
        anchor.item = menu_rect{item.x() + t.row_margin, item.y(), item.width() - 2 * t.row_margin, item.height()};
        anchor.text_x = anchor.item.x + t.row_padding_h + t.icon_size + t.row_spacing;
    }

    anchor.window = menu_rect{
        origin.x() + margin,
        origin.y() + margin,
        this->window->width() - 2 * margin,
        this->window->height() - 2 * margin,
    };

    if (const QScreen *screen = this->window->screen(); screen != nullptr) {
        anchor.screen = to_menu_rect(screen->availableGeometry());
    }
    return true;
}

bool App::place_menu() {
    menu_anchor anchor;
    if (!this->selected_anchor(&anchor)) {
        return false;
    }
    anchor.at_pointer = this->menu_at_pointer;
    anchor.pointer_x = this->menu_offset.x();
    anchor.pointer_y = this->menu_offset.y();

    const Theme &t = *this->theme;
    const int width = menu_frame_width(this->menu, t);
    const menu_rect frame = menu_place(anchor, width, this->menu_model->frame_height());
    set_frame_geometry(this->menu, frame, t.shadow_margin);
    return true;
}

// the grid row's delegate holds a repeater of cells, a list row's delegate is the item
// the view creates delegates only around what it shows: a selection moved past them before the
// scroll that follows it, or scrolled away from by the wheel, has none to ask
App::text_fit App::selected_fit() {
    row_place place;
    if (!this->model->selected_place(&place)) {
        return TEXT_WHOLE;
    }
    QQuickItem *delegate = this->selected_row(&place);
    const QObject *texts = delegate;
    if (delegate != nullptr && place.grid) {
        QObject *cells = delegate->property("cell_items").value<QObject *>();
        QQuickItem *cell = nullptr;
        const bool found = cells != nullptr && QMetaObject::invokeMethod(
                                                   cells, "itemAt", Q_RETURN_ARG(QQuickItem *, cell),
                                                   Q_ARG(int, static_cast<int>(place.column)));
        texts = found ? cell : nullptr;
    }
    if (texts == nullptr) {
        return TEXT_UNKNOWN;
    }
    const bool elided = texts->property("title_truncated").toBool() || texts->property("subtitle_truncated").toBool();
    return elided ? TEXT_ELIDED : TEXT_WHOLE;
}

void App::hide_label(bool restart) {
    if (restart && this->window->isVisible()) {
        this->label_timer.start();
    } else {
        this->label_timer.stop();
    }

    if (!this->label_shown) {
        return;
    }
    this->label_shown = false;
    if (this->label != nullptr) {
        this->label->hide();
    }
}

void App::show_label() {
    if (this->h == nullptr || this->label == nullptr || this->menu_open || !this->window->isVisible()) {
        return;
    }
    if (!this->place_label()) {
        return;
    }
    this->label_item = host_selection(this->h.get());
    this->label_shown = true;
    this->label->show();
}

bool App::place_label() {
    const result_item *item = host_selected_item(this->h.get());
    menu_anchor anchor;
    if (item == nullptr || this->selected_fit() != TEXT_ELIDED || !this->selected_anchor(&anchor)) {
        return false;
    }

    const Theme &t = *this->theme;
    const int max_width = anchor.grid ? 2 * anchor.item.width + t.grid_gap
                                      : anchor.item.x + anchor.item.width - t.row_padding_h - anchor.text_x;
    const int max_text_width = std::max(max_width - 2 * t.full_text_inset_h, 1);
    const bool has_subtitle = !item->subtitle.empty();

    QQuickItem *title = window_part<QQuickItem>(this->label, "title_text");
    QQuickItem *subtitle = window_part<QQuickItem>(this->label, "subtitle_text");
    if (title == nullptr || subtitle == nullptr) {
        return false;
    }

    // a Text lays out as soon as its text or width changes, its sizes read back at once.
    // implicitWidth is the unwrapped width
    title->setProperty("text", ui_qstring(item->title));
    subtitle->setProperty("text", ui_qstring(item->subtitle));
    subtitle->setVisible(has_subtitle);

    qreal natural = title->implicitWidth();
    if (has_subtitle) {
        natural = std::max(natural, subtitle->implicitWidth());
    }
    const int text_width = std::min(static_cast<int>(std::ceil(natural)), max_text_width);
    title->setWidth(text_width);
    subtitle->setWidth(text_width);

    qreal text_height = title->height();
    if (has_subtitle) {
        text_height += subtitle->height();
    }

    const int width = text_width + 2 * t.full_text_inset_h;
    const int height = static_cast<int>(std::ceil(text_height)) + 2 * t.full_text_inset_v;
    set_frame_geometry(this->label, label_place(anchor, t.full_text_gap, width, height), t.shadow_margin);
    return true;
}

void App::follow_label() {
    if (!this->label_shown || this->h == nullptr) {
        return;
    }
    if (!selection_same_position(host_selection(this->h.get()), this->label_item) || !this->place_label()) {
        this->hide_label(false);
    }
}

// a Text lays out as soon as its text changes, its height reads back at once
void App::refresh_detail() {
    if (this->footer_title == nullptr || this->footer_subtitle == nullptr) {
        return;
    }
    const result_item *item = this->h != nullptr ? host_selected_item(this->h.get()) : nullptr;
    // an unknown fit keeps the block as it is until a later call finds the delegate
    const text_fit fit = item != nullptr ? this->selected_fit() : TEXT_WHOLE;
    const bool shown = fit == TEXT_ELIDED || (fit == TEXT_UNKNOWN && this->detail_shown);
    const bool has_subtitle = shown && !item->subtitle.empty();

    // each text re-measures as soon as it is set. fitting in between would size the block to the
    // new title and the old subtitle, one window resize per step
    this->detail_shown = shown;
    this->detail_updating = true;
    this->footer_title->setProperty("text", shown ? ui_qstring(item->title) : QString{});
    this->footer_subtitle->setProperty("text", has_subtitle ? ui_qstring(item->subtitle) : QString{});
    this->footer_subtitle->setVisible(has_subtitle);
    this->detail_updating = false;
    this->fit_detail();
}

// the texts also wrap anew when the window's width changes. the window follows through
// layout_changed. at the height cap the result view shrinks instead, which may push the selected
// item out of view
void App::fit_detail() {
    if (this->footer_title == nullptr || this->footer_subtitle == nullptr) {
        return;
    }
    int height = 0;
    if (this->detail_shown) {
        qreal texts = this->footer_title->height();
        if (this->footer_subtitle->isVisible()) {
            texts += this->footer_subtitle->height();
        }
        // the inset counts a border on both sides, the line below the block belongs to the legend
        const Theme &t = *this->theme;
        height = static_cast<int>(std::ceil(texts)) + 2 * t.full_text_inset_v - t.border_width;
    }

    const int viewport = this->model->viewport_height();
    this->model->set_detail_height(height);
    if (this->model->viewport_height() != viewport) {
        this->scroll_to_selection();
    }
}

void App::follow_menu() {
    if (!this->menu_open || this->h == nullptr) {
        return;
    }
    if (!selection_same_position(host_selection(this->h.get()), this->menu_item) || !this->place_menu()) {
        this->close_menu();
    }
}

void App::section_reset(u32) {
    this->model->update();
    this->refresh_detail();
    this->follow_menu();
    this->follow_label();
}

void App::section_changed(u32 instance, const section_change &change) {
    this->model->update();
    this->model->update_images(instance, change.images);
    this->refresh_detail();
    this->follow_menu();
    this->follow_label();
}

void App::instances_replaced() {
    this->close_menu();
    // a reload is also how images that changed on disk get picked up
    this->images->clear();
    this->reset_model();
}

void App::host_diagnostics_changed() {
    this->model->update_host_diagnostics();
    this->refresh_detail();
    this->follow_menu();
    this->follow_label();
}

void App::selection_changed() {
    this->model->update();
    this->refresh_detail();
    this->follow_menu();
    this->hide_label(true);
}

void App::window_show() {
    this->hide_after_copy = false;
    this->hide_timer.stop();
    this->focus_timer.stop();
    place_window(this->window, host_config(this->h.get()), *this->theme, this->model->window_height());
    this->window->show();
    this->window->raise();
    this->window->requestActivate();
}

// the host already counts the window as hidden while the delayed hide waits
void App::window_hide() {
    if (!this->hide_after_copy) {
        this->hide_window();
        return;
    }
    this->hide_after_copy = false;
    this->close_menu();
    this->hide_label(false);
    this->hide_timer.start();
}

// the input holds the prompt meanwhile, leaving prompt mode reports the query again
void App::query_replaced(std::string_view query) {
    if (this->binder != nullptr && !this->prompting()) {
        this->binder->replace(ui_qstring(query));
    }
}

// entering clears the input before its length limit shrinks, which keeps a long query from being
// cut into a first prompt edit
void App::prompt_changed() {
    u32 instance = 0;
    std::string_view text;
    const bool prompting = this->h != nullptr && host_prompt(this->h.get(), &instance, &text);
    if (prompting) {
        this->close_menu();
        this->hide_label(false);
        if (this->binder != nullptr) {
            this->binder->replace(QString{});
        }
    }
    if (this->binder != nullptr) {
        this->binder->set_prompt(prompting, ui_qstring(text));
    }
    this->model->update();
    this->refresh_detail();
}

void App::clipboard_copy(std::string_view text, bool sensitive, u32 clear_seconds) {
    this->clipboard.copy(text, sensitive, clear_seconds);

    // opt-in XWayland bridge workaround
    // some XWayland bridges drop X clipboard data when no window exists or has focus for "security" reasons
    const u32 delay_ms = this->h != nullptr ? host_config(this->h.get()).copy_hide_delay_ms : 0;
    this->hide_after_copy = delay_ms != 0 && this->window->isVisible();
    if (this->hide_after_copy) {
        // config caps it at 2^31 - 1
        this->hide_timer.setInterval(static_cast<int>(delay_ms));
    }
}

void App::quit_requested() {
    QCoreApplication::quit();
}

bool App::menu_shown() const {
    return this->menu_open;
}

bool App::prompting() const {
    u32 instance = 0;
    std::string_view text;
    return this->h != nullptr && host_prompt(this->h.get(), &instance, &text);
}

bool App::pointer_events() const {
    return this->h == nullptr || host_config(this->h.get()).pointer_events;
}

// moves the view at once, a wheel notch by the desktop's lines per notch with a list row as the line
void App::wheel(int angle, int pixels) {
    if (this->list == nullptr) {
        return;
    }
    const qreal lines = QGuiApplication::styleHints()->wheelScrollLines();
    const qreal distance = pixels != 0 ? pixels : angle / 120.0 * lines * this->theme->list_row_height;

    const QQuickItem *view = this->list;
    const qreal origin = view->property("originY").toReal();
    const qreal top = origin - view->property("topMargin").toReal();
    const qreal bottom =
        origin + view->property("contentHeight").toReal() + view->property("bottomMargin").toReal() - view->height();
    const qreal y = std::round(view->property("contentY").toReal() - distance);
    this->list->setProperty("contentY", std::clamp(y, top, std::max(top, bottom)));
}

bool App::run_key(const key_action &action) {
    // consumed: typed text must not become a query for a window the host counts as hidden
    if (this->hide_timer.isActive()) {
        return true;
    }
    if (action.close_menu) {
        this->close_menu();
    }

    host *h = this->h.get();

    switch (action.command) {
        case key_command::pass:
            return false;
        case key_command::hide:
            this->hide_window();
            return true;
        case key_command::navigate_up:
            this->navigate(selection_move::up);
            return true;
        case key_command::navigate_down:
            this->navigate(selection_move::down);
            return true;
        case key_command::navigate_left:
            return this->navigate(selection_move::left);
        case key_command::navigate_right:
            return this->navigate(selection_move::right);
        case key_command::page_up:
            this->navigate(selection_move::page_up);
            return true;
        case key_command::page_down:
            this->navigate(selection_move::page_down);
            return true;
        case key_command::activate:
            if (h != nullptr) {
                host_activate(h, 0);
            }
            return true;
        case key_command::complete:
            if (h != nullptr) {
                host_complete(h);
            }
            return true;
        case key_command::clear_query:
            // the edit reaches the host like typing does
            if (this->binder != nullptr) {
                this->binder->replace(QString{});
            }
            return true;
        case key_command::toggle_menu:
            if (this->menu_open) {
                this->close_menu();
            } else {
                this->open_menu(nullptr);
            }
            return true;
        case key_command::menu_up:
            this->menu_model->move(false);
            return true;
        case key_command::menu_down:
            this->menu_model->move(true);
            return true;
        case key_command::menu_run:
            this->run_menu_row(this->menu_model->highlighted());
            return true;
        case key_command::submit_prompt:
            if (h != nullptr) {
                host_prompt_submit(h);
            }
            return true;
        case key_command::cancel_prompt:
            if (h != nullptr) {
                host_prompt_cancel(h);
            }
            return true;
        case key_command::none:
        default:
            return true;
    }
}

bool App::item_under(QPointF at, u32 *instance, u32 *item) const {
    if (this->list == nullptr) {
        return false;
    }
    const QPointF in_view = this->list->mapFromScene(at);
    if (!this->list->contains(in_view)) {
        return false;
    }

    const qreal x = in_view.x() + this->list->property("contentX").toReal();
    const qreal y = in_view.y() + this->list->property("contentY").toReal();
    int row = -1;
    const bool found =
        QMetaObject::invokeMethod(this->list, "indexAt", Q_RETURN_ARG(int, row), Q_ARG(qreal, x), Q_ARG(qreal, y));
    if (!found || row < 0) {
        return false;
    }

    QQuickItem *delegate = nullptr;
    QMetaObject::invokeMethod(this->list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, delegate), Q_ARG(int, row));
    if (delegate == nullptr) {
        return false;
    }
    const QPointF in_row = delegate->mapFromScene(at);
    return this->model->hit_item(static_cast<u32>(row), in_row.x(), in_row.y(), delegate->width(), instance, item);
}

bool App::over_input(QPointF at) const {
    const QQuickItem *input =
        this->binder != nullptr ? qobject_cast<const QQuickItem *>(this->binder->target()) : nullptr;
    return input != nullptr && input->contains(input->mapFromScene(at));
}

// a left or right click acts on the item both the press and the release hit. a middle click
// pastes anywhere
void App::click(Qt::MouseButton button, QPointF press, QPointF release) {
    host *h = this->h.get();
    if (h == nullptr || this->hide_timer.isActive()) {
        return;
    }

    if (button == Qt::MiddleButton) {
        if (host_config(h).middle_click_paste && this->binder != nullptr) {
            const QClipboard *clipboard = QGuiApplication::clipboard();
            if (clipboard != nullptr && clipboard->supportsSelection()) {
                this->binder->insert(clipboard->text(QClipboard::Selection));
            }
        }
        return;
    }

    u32 instance = 0;
    u32 item = 0;
    u32 released_instance = 0;
    u32 released_item = 0;
    if (!this->item_under(press, &instance, &item) ||
        !this->item_under(release, &released_instance, &released_item) ||
        instance != released_instance ||
        item != released_item ||
        !host_select(h, instance, item)) {
        return;
    }

    if (button == Qt::LeftButton) {
        host_activate(h, 0);
    } else if (button == Qt::RightButton) {
        this->open_menu(&release);
    }
}

// the host reports a selection change only when the position differs
void App::hover(QPointF at) {
    u32 instance = 0;
    u32 item = 0;
    if (this->h != nullptr && this->item_under(at, &instance, &item)) {
        host_select(this->h.get(), instance, item);
    }
}

bool App::menu_contains(QPointF at) const {
    if (this->menu == nullptr) {
        return false;
    }
    const int margin = this->theme->shadow_margin;
    const QRectF frame{
        static_cast<qreal>(margin),
        static_cast<qreal>(margin),
        static_cast<qreal>(this->menu->width() - 2 * margin),
        static_cast<qreal>(this->menu->height() - 2 * margin),
    };
    return frame.contains(at);
}

bool App::menu_row_under(QPointF at, u32 *row) const {
    if (!this->menu_open || this->menu == nullptr) {
        return false;
    }
    const int margin = this->theme->shadow_margin;
    return this->menu_model->row_at(at.x() - margin, at.y() - margin, this->menu->width() - 2 * margin, row);
}

void App::menu_hover(QPointF at) {
    u32 row = 0;
    if (this->menu_row_under(at, &row)) {
        this->menu_model->set_highlight(row);
    }
}

void App::menu_click(QPointF at) {
    u32 row = 0;
    if (this->menu_row_under(at, &row)) {
        this->run_menu_row(row);
    }
}
