#include "ui/app.h"

#include <QCoreApplication>
#include <QSocketNotifier>
#include <QWindow>

#include <new>
#include <utility>

App::App(QWindow *window) : window(window) {
    this->window->setFlags(Qt::Window | Qt::FramelessWindowHint | Qt::CustomizeWindowHint | Qt::WindowCloseButtonHint);
}

// the window outlives the app and may still change visibility as it goes
App::~App() {
    QObject::disconnect(this->visibility);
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
        if (this->h != nullptr) {
            host_window_visible(this->h.get(), visible);
        }
    });

    return true;
}

void App::section_reset(u32) {}

void App::section_changed(u32, const section_change &) {}

void App::instances_replaced() {}

void App::host_diagnostics_changed() {}

void App::selection_changed() {}

void App::window_show() {
    this->window->show();
    this->window->raise();
    this->window->requestActivate();
}

void App::window_hide() {
    this->window->hide();
}

void App::query_replaced(std::string_view) {}

void App::clipboard_copy(std::string_view text, bool sensitive, u32 clear_seconds) {
    this->clipboard.copy(text, sensitive, clear_seconds);
}

void App::quit_requested() {
    QCoreApplication::quit();
}
