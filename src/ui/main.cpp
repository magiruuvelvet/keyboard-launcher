#include "builtins/builtin.h"
#include "core/config.h"
#include "core/env.h"
#include "core/example_config.h"
#include "core/host.h"
#include "core/ipc.h"
#include "core/lock.h"
#include "core/log.h"
#include "core/nondumpable.h"
#include "core/paths.h"
#include "ui/app.h"
#include "ui/image_provider.h"
#include "ui/menu_model.h"
#include "ui/result_model.h"
#include "ui/theme.h"

#include <QByteArray>
#include <QGuiApplication>
#include <QLocale>
#include <QLoggingCategory>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QString>
#include <QVariant>
#include <QWindow>

#include <cstddef>
#include <cstdio>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef KBD_LAUNCHER_PLATFORM_POSIX
#include "core/wake.h"

#include <QCoreApplication>
#include <QSocketNotifier>

#include <atomic>
#include <cerrno>
#include <memory>

#include <signal.h>
#endif // KBD_LAUNCHER_PLATFORM_POSIX

namespace {

#ifdef KBD_LAUNCHER_PLATFORM_POSIX
constexpr int SHUTDOWN_SIGNALS[] = {SIGINT, SIGTERM};
constexpr std::size_t SHUTDOWN_SIGNAL_COUNT = sizeof(SHUTDOWN_SIGNALS) / sizeof(SHUTDOWN_SIGNALS[0]);

// read by the handler, which may run on any thread
std::atomic<wake *> shutdown_wake{nullptr};
static_assert(std::atomic<wake *>::is_always_lock_free);

void on_shutdown_signal(int) {
    const int saved = errno;
    if (wake *w = shutdown_wake.load(); w != nullptr) {
        wake_signal(w);
    }
    errno = saved;
}

// SIGINT and SIGTERM end the event loop like the quit command, which lets the host tear down its
// instances, the IPC server and the lock. signals the host was started with ignored stay ignored
class ShutdownSignals final {
    wake_ptr w;
    std::unique_ptr<QSocketNotifier> notifier;
    struct sigaction previous[SHUTDOWN_SIGNAL_COUNT] = {};
    bool caught[SHUTDOWN_SIGNAL_COUNT] = {};

public:
    explicit ShutdownSignals() = default;

    // the application must exist. false with error
    bool install(std::string *error) {
        this->w = wake_open(error);
        if (this->w == nullptr) {
            return false;
        }

        this->notifier.reset(new (std::nothrow) QSocketNotifier{wake_fd(this->w.get()), QSocketNotifier::Read});
        if (this->notifier == nullptr) {
            *error = "cannot watch the signal descriptor: out of memory";
            return false;
        }

        wake *raised = this->w.get();
        QObject::connect(this->notifier.get(), &QSocketNotifier::activated, [raised] {
            wake_clear(raised);
            QCoreApplication::quit();
        });

        shutdown_wake.store(raised);

        struct sigaction action = {};
        action.sa_handler = on_shutdown_signal;
        sigemptyset(&action.sa_mask);
        action.sa_flags = SA_RESTART;

        for (std::size_t i = 0; i < SHUTDOWN_SIGNAL_COUNT; ++i) {
            if (::sigaction(SHUTDOWN_SIGNALS[i], nullptr, &this->previous[i]) != 0 ||
                this->previous[i].sa_handler == SIG_IGN) {
                continue;
            }

            this->caught[i] = ::sigaction(SHUTDOWN_SIGNALS[i], &action, nullptr) == 0;
        }

        return true;
    }

    // a signal during teardown takes its previous action, which keeps a plugin stuck in destroy
    // from holding the process
    void restore() {
        for (std::size_t i = 0; i < SHUTDOWN_SIGNAL_COUNT; ++i) {
            if (this->caught[i]) {
                ::sigaction(SHUTDOWN_SIGNALS[i], &this->previous[i], nullptr);
                this->caught[i] = false;
            }
        }
    }

    // the descriptor stays open: a handler already running on another thread may still write
    // to it, and a closed descriptor number may be reused by then
    ~ShutdownSignals() {
        this->restore();
        shutdown_wake.store(nullptr);
        static_cast<void>(this->w.release());
    }

    ShutdownSignals(const ShutdownSignals &) = delete;
    ShutdownSignals &operator=(const ShutdownSignals &) = delete;
};
#endif // KBD_LAUNCHER_PLATFORM_POSIX

constexpr int EXIT_OK = 0;
constexpr int EXIT_NO_HOST = 1; // also the host's failure to start
constexpr int EXIT_USAGE = 2;
constexpr int EXIT_HOST_ERROR = 3;
constexpr int EXIT_WRITE_FAILED = 1;

constexpr std::string_view USAGE = "usage: keyboard-launcher [toggle|show|hide|reload|quit|--print-example-config]";
constexpr std::string_view PRINT_EXAMPLE_CONFIG = "--print-example-config";

int print_example_config() {
    const std::string_view text = example_config_text();
    if (std::fwrite(text.data(), 1, text.size(), stdout) != text.size() || std::fflush(stdout) != 0) {
        log_write("", "cannot write the example configuration to stdout");
        return EXIT_WRITE_FAILED;
    }
    return EXIT_OK;
}

bool resolve_paths(host_paths *out) {
    std::string error;
    if (!paths_resolve(paths_inputs_from_process(), out, &error)) {
        log_write("", error);
        return false;
    }
    return true;
}

// the client never creates a QGuiApplication, which keeps it free of any display connection
int run_client(std::string_view word) {
    ipc_command command = ipc_command::toggle;
    if (!ipc_parse_command(word, &command)) {
        log_write("", USAGE);
        return EXIT_USAGE;
    }

    host_paths paths;
    if (!resolve_paths(&paths)) {
        return EXIT_NO_HOST;
    }

    std::vector<std::string> diagnostics;
    switch (ipc_client_send(paths.socket_file, command, &diagnostics)) {
        case ipc_client_status::ok:
            return EXIT_OK;
        case ipc_client_status::no_host:
            log_write("", "no host is running");
            return EXIT_NO_HOST;
        case ipc_client_status::host_error:
        case ipc_client_status::failed:
        default:
            for (const std::string &diagnostic : diagnostics) {
                log_write("", diagnostic);
            }
            return EXIT_HOST_ERROR;
    }
}

// false when the host can't run at all. leftovers of a crashed host only get logged
bool prepare_host_dirs(const host_paths &paths, lock_ptr *lock) {
    std::string error;
    if (!paths_prepare_private_root(paths.runtime_dir, &error)) {
        log_write("", error);
        return false;
    }

    switch (lock_acquire(paths.lock_file, lock, &error)) {
        case lock_status::acquired:
            break;
        case lock_status::held:
            log_write("", "another host is running");
            return false;
        case lock_status::failed:
        default:
            log_write("", error);
            return false;
    }

    if (!paths_prepare_private_root(paths.temporary_root, &error) ||
        !paths_remove_tree(paths.temporary_root, paths.instances_dir, &error)) {
        log_write("", error);
    }
    return true;
}

int run_host(int argc, char **argv) {
    host_paths paths;
    lock_ptr lock;
    if (!resolve_paths(&paths) || !prepare_host_dirs(paths, &lock)) {
        return EXIT_NO_HOST;
    }

    host_params params;
    params.paths = paths;
    params.privileged = {&builtin_plugin()};
    params.serve_ipc = true;
    config_load(paths.config_file, paths.home, params.privileged, &params.cfg, &params.config_errors);

    if (const std::string_view backend = params.cfg.interface_backend; backend != INTERFACE_BACKEND_AUTO) {
        if (!env_override(&params.env, "QT_QPA_PLATFORM", std::string{backend}.c_str())) {
            log_write("", "cannot set QT_QPA_PLATFORM");
            return EXIT_NO_HOST;
        }
    }

    // the host never writes through Qt's uncategorized debug output, while plugin libraries such as
    // libkiten print every load and search there. QT_LOGGING_RULES still takes precedence
    QLoggingCategory::setFilterRules(QStringLiteral("default.debug=false"));

    QGuiApplication application{argc, argv};

    // read once, after the application exists, since platform integrations may supply the list
    for (const QString &tag : QLocale::system().uiLanguages()) {
        const QByteArray utf8 = tag.toUtf8();
        params.detected_languages.emplace_back(utf8.constData(), static_cast<std::size_t>(utf8.size()));
    }

    // a resident host: only quit ends it
    QGuiApplication::setQuitOnLastWindowClosed(false);

    // the shadow around the frame needs a translucent window
    QQuickWindow::setDefaultAlphaBuffer(true);
    QQmlApplicationEngine engine;
    const Theme *theme = engine.singletonInstance<Theme *>("kbd_launcher", "Theme");

    // parented to the engine, which deletes the windows and the image provider that use them first
    ImageCache *images = theme == nullptr ? nullptr : new (std::nothrow) ImageCache{theme, &engine};
    ResultModel *model = images == nullptr ? nullptr : new (std::nothrow) ResultModel{theme, images, &engine};
    MenuModel *menu = theme == nullptr ? nullptr : new (std::nothrow) MenuModel{theme, &engine};

    if (model == nullptr || menu == nullptr || !image_provider_install(&engine, images)) {
        log_write("", "cannot create the result models");
        return EXIT_NO_HOST;
    }

    engine.setInitialProperties(
        {
            {QStringLiteral("results"), QVariant::fromValue(model)},
            {QStringLiteral("menu"), QVariant::fromValue(menu)},
        });

    engine.loadFromModule("kbd_launcher", "Main");

    QWindow *window = engine.rootObjects().isEmpty() ? nullptr : qobject_cast<QWindow *>(engine.rootObjects().first());
    if (window == nullptr) {
        log_write("", "cannot load the window");
        return EXIT_NO_HOST;
    }

    App app{window, theme, model, menu, images};
    std::string error;
    if (!app.start(std::move(params), &error)) {
        log_write("", error);
        return EXIT_NO_HOST;
    }

#ifdef KBD_LAUNCHER_PLATFORM_POSIX
    ShutdownSignals shutdown_signals;
    if (!shutdown_signals.install(&error)) {
        log_write("", error);
        return EXIT_NO_HOST;
    }
    const int code = QGuiApplication::exec();

    // the app tears the host down after this
    shutdown_signals.restore();
    return code;
#else
    return QGuiApplication::exec();
#endif
}

} // namespace

int main(int argc, char **argv) {
#ifdef KBD_LAUNCHER_NONDUMPABLE
    if (std::string error; !nondumpable_apply(&error)) {
        log_write("", error);
        return EXIT_NO_HOST;
    }
#endif

    if (argc == 1) {
        return run_host(argc, argv);
    }

    if (argc == 2) {
        if (argv[1] == PRINT_EXAMPLE_CONFIG) {
            return print_example_config();
        }
        return run_client(argv[1]);
    }

    log_write("", USAGE);
    return EXIT_USAGE;
}
