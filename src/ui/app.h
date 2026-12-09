#pragma once

#include "core/host.h"
#include "core/types.h"
#include "ui/clipboard.h"
#include "ui/key_filter.h"

#include <QMetaObject>

#include <memory>
#include <string>
#include <string_view>

class QSocketNotifier;
class QWindow;
class QueryBinder;
class ResultModel;
class Theme;

// the host's display side: owns the host and delivers its wake descriptor to host_on_wake
class App final : public HostSink {
    QWindow *window;
    const Theme *theme;
    ResultModel *model;
    QueryBinder *binder; // nullptr when the window declares none
    KeyFilter key_filter;
    Clipboard clipboard;
    host_ptr h;
    // declared after h: it goes first, while the descriptor it watches is still open
    std::unique_ptr<QSocketNotifier> notifier;
    QMetaObject::Connection visibility;
    QMetaObject::Connection focus;
    QMetaObject::Connection layout;
    QMetaObject::Connection edits;

    void reset_model();
    void fit_height();

public:
    // the window's query_binder property supplies the query input
    explicit App(QWindow *window, const Theme *theme, ResultModel *model);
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

    App(const App &) = delete;
    App &operator=(const App &) = delete;
};
