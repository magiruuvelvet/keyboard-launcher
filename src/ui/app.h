#pragma once

#include "core/host.h"
#include "core/selection.h"
#include "core/types.h"
#include "ui/clipboard.h"
#include "ui/key_filter.h"

#include <QMetaObject>
#include <QTimer>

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
    QQuickItem *list;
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
    bool menu_open = false;
    selection menu_item; // position the open menu belongs to
    // coalesces row, scroll and size changes into one visibility report per event loop pass
    QTimer visible_timer;

    void reset_model();
    void report_visible();
    void fit_height();
    void hide_window();
    bool navigate(selection_move move);
    void scroll_to_selection();
    void open_menu();
    void close_menu();
    // false when the menu's item is out of view
    bool place_menu();
    // after the rows or the selection changed
    void follow_menu();

public:
    // the window's query_binder, action_menu and result_list properties supply the query input,
    // the menu window and the result view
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
    void clipboard_copy(std::string_view text, bool sensitive, u32 clear_seconds) override;
    void quit_requested() override;

    bool menu_shown() const override;
    bool run_key(const key_action &action) override;
    void wheel(int angle, int pixels) override;

    App(const App &) = delete;
    App &operator=(const App &) = delete;
};
