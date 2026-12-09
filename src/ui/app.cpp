#include "ui/app.h"

#include <QCoreApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QRect>
#include <QScreen>
#include <QSocketNotifier>
#include <QWindow>

#include <cmath>
#include <new>
#include <utility>

namespace {

// centered on the pointer's screen, the top edge at a fraction of its available height
void place_window(QWindow *window, const config &cfg) {
    QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }
    // config caps the width at 2^31 - 1, which keeps the arithmetic within int
    const int width = static_cast<int>(cfg.window_width);
    if (screen == nullptr) {
        window->resize(width, window->height());
        return;
    }
    const QRect available = screen->availableGeometry();
    const int x = available.x() + (available.width() - width) / 2;
    const int y = available.y() + static_cast<int>(std::lround(cfg.window_top * available.height()));
    window->setScreen(screen);
    window->setGeometry(x, y, width, window->height());
}

} // namespace

// Qt::Tool keeps the window out of taskbars and pagers
App::App(QWindow *window) : window(window), key_filter(window) {
    this->window->setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    this->focus = QObject::connect(this->window, &QWindow::activeChanged, this->window, [this] {
        if (!this->window->isActive() && this->window->isVisible()) {
            this->window->hide();
        }
    });
}

// the window outlives the app and may still change visibility as it goes
App::~App() {
    QObject::disconnect(this->focus);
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
    place_window(this->window, host_config(this->h.get()));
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
