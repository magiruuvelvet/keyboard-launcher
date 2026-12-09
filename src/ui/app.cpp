#include "ui/app.h"

#include "ui/query_binder.h"
#include "ui/result_model.h"
#include "ui/theme.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QRect>
#include <QScreen>
#include <QSocketNotifier>
#include <QString>
#include <QVariant>
#include <QWindow>

#include <cmath>
#include <new>
#include <utility>

namespace {

// the window extends past the visible frame by the shadow margin on every side. config caps the
// width at 2^31 - 1, the margin is small: the sum may still exceed int, which clamps it
int window_width(const config &cfg, const Theme &theme) {
    const s64 width = static_cast<s64>(cfg.window_width) + 2 * theme.shadow_margin;
    return width > 0x7fffffff ? 0x7fffffff : static_cast<int>(width);
}

// the frame centered on the pointer's screen, its top edge at a fraction of the available height
void place_window(QWindow *window, const config &cfg, const Theme &theme) {
    QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }
    const int width = window_width(cfg, theme);
    if (screen == nullptr) {
        window->resize(width, window->height());
        return;
    }
    const QRect available = screen->availableGeometry();
    const int x = available.x() + (available.width() - width) / 2;
    const int y =
        available.y() + static_cast<int>(std::lround(cfg.window_top * available.height())) - theme.shadow_margin;
    window->setScreen(screen);
    window->setGeometry(x, y, width, window->height());
}

} // namespace

// Qt::Tool keeps the window out of taskbars and pagers
App::App(QWindow *window, const Theme *theme, ResultModel *model)
    : window(window),
      theme(theme),
      model(model),
      binder(window->property("query_binder").value<QueryBinder *>()),
      key_filter(window) {
    this->window->setTitle(QStringLiteral("keyboard-launcher"));
    this->window->setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    this->focus = QObject::connect(this->window, &QWindow::activeChanged, this->window, [this] {
        if (!this->window->isActive() && this->window->isVisible()) {
            this->window->hide();
        }
    });
    this->layout = QObject::connect(this->model, &ResultModel::layout_changed, this->window, [this] {
        this->fit_height();
    });
}

// the window and the model outlive the app and may still signal as they go
App::~App() {
    QObject::disconnect(this->focus);
    QObject::disconnect(this->visibility);
    QObject::disconnect(this->layout);
    QObject::disconnect(this->edits);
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

    if (this->binder != nullptr) {
        this->edits = QObject::connect(this->binder, &QueryBinder::edited, this->window, [this](const QString &text) {
            const QByteArray utf8 = text.toUtf8();
            host_set_query(this->h.get(), std::string_view{utf8.constData(), static_cast<std::size_t>(utf8.size())});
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
}

// keeps the top edge where it is, the height follows the content
void App::fit_height() {
    if (this->h == nullptr) {
        return;
    }
    this->window->resize(window_width(host_config(this->h.get()), *this->theme), this->model->window_height());
}

void App::section_reset(u32) {
    this->model->update();
}

void App::section_changed(u32 instance, const section_change &change) {
    this->model->update();
    this->model->update_images(instance, change.images);
}

void App::instances_replaced() {
    this->reset_model();
}

void App::host_diagnostics_changed() {
    this->model->update_host_diagnostics();
}

void App::selection_changed() {
    this->model->update();
}

void App::window_show() {
    place_window(this->window, host_config(this->h.get()), *this->theme);
    this->fit_height();
    this->window->show();
    this->window->raise();
    this->window->requestActivate();
}

void App::window_hide() {
    this->window->hide();
}

void App::query_replaced(std::string_view query) {
    if (this->binder != nullptr) {
        this->binder->replace(QString::fromUtf8(query.data(), static_cast<qsizetype>(query.size())));
    }
}

void App::clipboard_copy(std::string_view text, bool sensitive, u32 clear_seconds) {
    this->clipboard.copy(text, sensitive, clear_seconds);
}

void App::quit_requested() {
    QCoreApplication::quit();
}
