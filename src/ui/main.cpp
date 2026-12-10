#include "core/config.h"
#include "core/env.h"
#include "core/host.h"
#include "core/ipc.h"
#include "core/lock.h"
#include "core/log.h"
#include "core/paths.h"
#include "plugins/builtin/builtin.h"
#include "ui/app.h"
#include "ui/image_provider.h"
#include "ui/menu_model.h"
#include "ui/result_model.h"
#include "ui/theme.h"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QString>
#include <QVariant>
#include <QWindow>

#include <new>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr int EXIT_OK = 0;
constexpr int EXIT_NO_HOST = 1; // also the host's failure to start
constexpr int EXIT_USAGE = 2;
constexpr int EXIT_HOST_ERROR = 3;

constexpr std::string_view USAGE = "usage: keyboard-launcher [toggle|show|hide|reload|quit]";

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
    // the original values go to child processes
    env_snapshot env;
#ifdef KBD_LAUNCHER_X11
    if (!env_override(&env, "QT_QPA_PLATFORM", "xcb")) {
        log_write("", "cannot set QT_QPA_PLATFORM");
        return EXIT_NO_HOST;
    }
#endif

    host_paths paths;
    lock_ptr lock;
    if (!resolve_paths(&paths) || !prepare_host_dirs(paths, &lock)) {
        return EXIT_NO_HOST;
    }

    host_params params;
    params.paths = paths;
    const std::span<const host_builtin> builtins = builtin_table();
    params.builtins.assign(builtins.begin(), builtins.end());
    params.env = std::move(env);
    params.serve_ipc = true;
    config_load(paths.config_file, paths.home, &params.cfg, &params.config_errors);

    QGuiApplication application{argc, argv};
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
    return QGuiApplication::exec();
}

} // namespace

int main(int argc, char **argv) {
    if (argc == 1) {
        return run_host(argc, argv);
    }
    if (argc == 2) {
        return run_client(argv[1]);
    }
    log_write("", USAGE);
    return EXIT_USAGE;
}
