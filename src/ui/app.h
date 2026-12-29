#pragma once

#include "core/host.h"
#include "core/selection.h"
#include "core/types.h"
#include "ui/clipboard.h"
#include "ui/key_filter.h"
#include "ui/menu_place.h"

#include <QMetaObject>
#include <QPoint>
#include <QPointF>
#include <QTimer>
#include <Qt>

#include <memory>
#include <string>
#include <string_view>

class ImageCache;
class MenuModel;
class QQuickItem;
class QSocketNotifier;
class QWindow;
class QueryBinder;
class ResultModel;
class Theme;
struct row_place;

// the host's display side: owns the host and delivers its wake descriptor to host_on_wake
class App final : public HostSink, public KeyTarget {
    QWindow *window;
    const Theme *theme;
    ResultModel *model;
    MenuModel *menu_model;
    ImageCache *images;
    // nullptr when the window declares none
    QueryBinder *binder;
    QWindow *menu;
    QWindow *label; // the full-text label, nullptr when the window declares none
    QQuickItem *list;
    // the footer's full-text block
    QQuickItem *footer_title;
    QQuickItem *footer_subtitle;
    bool detail_shown = false;
    bool detail_updating = false; // refresh_detail is setting the texts, which fits once at the end
    KeyFilter key_filter;
    Clipboard clipboard;
    host_ptr h;
    // declared after h: it goes first, while the descriptor it watches is still open
    std::unique_ptr<QSocketNotifier> notifier;
    QMetaObject::Connection visibility;
    QMetaObject::Connection focus;
    QMetaObject::Connection layout;
    QMetaObject::Connection scroll;
    QMetaObject::Connection menu_visibility;
    QMetaObject::Connection edits;
    QMetaObject::Connection title_height;
    QMetaObject::Connection subtitle_height;
    bool menu_open = false;
    selection menu_item; // position the open menu belongs to
    // opened by a right click, with the pointer's offset to the item's top left corner
    bool menu_at_pointer = false;
    QPoint menu_offset;
    // coalesces row, scroll and size changes into one visibility report per event loop pass
    QTimer visible_timer;
    // the delay before the full-text label shows for a selection that rests on an item
    QTimer label_timer;
    bool label_shown = false;
    selection label_item; // position the shown label belongs to
    // set by a copy under clipboard.copy_hide_delay_ms: the next host hide waits for hide_timer,
    // which ignores input meanwhile
    bool hide_after_copy = false;
    QTimer hide_timer;
    // runs while focus loss waits out window.hide_on_focus_loss_delay_ms, regaining focus stops it
    QTimer focus_timer;

    void reset_model();
    // read on every focus change, which applies a reloaded value right away
    bool hides_on_focus_loss() const;
    void focus_changed();
    void report_visible();
    void fit_height();
    void hide_window();
    bool navigate(selection_move move);
    void scroll_to_selection();
    // at the pointer, in window coordinates, or at the item when nullptr
    void open_menu(const QPointF *pointer);
    void close_menu();
    void run_menu_row(u32 row);
    // the selected item's row delegate, nullptr when the view holds none for it
    QQuickItem *selected_row(row_place *place);
    // the selected item's place in global coordinates. false when it is out of view
    bool selected_anchor(menu_anchor *out);

    enum text_fit {
        TEXT_WHOLE,
        TEXT_ELIDED,
        TEXT_UNKNOWN,
    };

    // whether the selected item's title or subtitle is elided in its row or cell. unknown while
    // the view holds no delegate for it, whole without a selected item in the rows
    text_fit selected_fit();
    // hides the full-text label, and with restart starts its delay over
    void hide_label(bool restart);
    void show_label();
    // false when the selected item is out of view or shows its texts whole
    bool place_label();
    // after the rows, the scroll position or the window size changed
    void follow_label();
    // shows the selected item's whole texts in the footer while either is elided, hides them
    // otherwise. after the rows or the selection changed
    void refresh_detail();
    // sizes the block to its texts
    void fit_detail();
    // false when the menu's item is out of view
    bool place_menu();
    // the item under a point of the window, false over anything else
    bool item_under(QPointF at, u32 *instance, u32 *item) const;
    // the open menu's row under a point of the menu window
    bool menu_row_under(QPointF at, u32 *row) const;
    // after the rows or the selection changed
    void follow_menu();

public:
    // the window's query_binder, action_menu, full_text, result_list, footer_title and
    // footer_subtitle properties supply the query input, the menu window, the full-text label
    // window, the result view and the footer's full-text block
    explicit App(QWindow *window, const Theme *theme, ResultModel *model, MenuModel *menu_model, ImageCache *images);
    ~App() override;

    // creates the host with this as its sink. false with error
    bool start(host_params params, std::string *error);

    void section_reset(u32 instance) override;
    void section_changed(u32 instance, const section_change &change) override;
    void instances_replaced() override;
    void host_diagnostics_changed() override;
    void selection_changed() override;
    void window_show() override;
    void window_hide() override;
    void query_replaced(std::string_view query) override;
    void prompt_changed() override;
    void clipboard_copy(std::string_view text, bool sensitive, u32 clear_seconds) override;
    void quit_requested() override;

    bool menu_shown() const override;
    bool prompting() const override;
    bool pointer_events() const override;
    bool run_key(const key_action &action) override;
    void wheel(int angle, int pixels) override;
    bool over_input(QPointF at) const override;
    void click(Qt::MouseButton button, QPointF press, QPointF release) override;
    void hover(QPointF at) override;
    bool menu_contains(QPointF at) const override;
    void menu_hover(QPointF at) override;
    void menu_click(QPointF at) override;

    App(const App &) = delete;
    App &operator=(const App &) = delete;
};
