# keyboard-launcher: initial implementation

Revision 4, 2026-11-28. Specification: [`0001-initial.md`](0001-initial.md). UI mockup: [`0001-initial-mockup.html`](0001-initial-mockup.html).

- The stack is C++20 with CMake and Qt 6.9 or newer. The GUI is always built.
- Threading uses `std::thread` and `std::atomic`; `std::jthread` and stop tokens are not used. String formatting uses the bundled `fmt`.
- C++20 modules are not used. Plugin libraries are CMake `MODULE` libraries, which are shared libraries meant only for `dlopen`.

## Module boundaries

- `src/core` holds the host logic, including the plugin system, and is free of Qt.
- `src/plugins/<name>` holds the bundled plugin libraries and is free of Qt. `src/plugins/builtin` is the only exception.
- `src/ui` is the Qt GUI application, with `src/ui/main.cpp` as the Qt entry point. It is the only module that converts between Qt and C++ types.
- Core does not depend on `builtin`. `main()` passes the builtin descriptors to the host as a table keyed by id.
- Platform-bound files are selected with `kbd_launcher_platform_sources`, so an unported system fails at configure time.

## Source tree

| Path | Contents |
|---|---|
| `src/core/plugin_abi.h` | C ABI header, the only core header plugins include. |
| `src/core/str.h` | `kbl_str` and `std::string_view` conversion. |
| `src/core/types.h` | Fixed-width integer and float aliases (`u32`, `s64`, `f32`, ...). |
| `src/core/log.{h,cpp}` | Log lines to stderr, tagged by instance. |
| `src/core/paths.{h,cpp}` | Runtime, config, temporary and persistent directories. |
| `src/core/env.{h,cpp}` | Platform variable snapshot and child `envp` construction. |
| `src/core/config.{h,cpp}` | Config struct, defaults, validation. |
| `src/core/config_yaml.cpp` | rapidyaml guarded parse and tree-to-config conversion. |
| `src/core/trigger.{h,cpp}` | Trigger compilation and matching. |
| `src/core/results.{h,cpp}` | Per-instance sections, item validation, cap. |
| `src/core/selection.{h,cpp}` | Selection modes and keyboard navigation. |
| `src/core/instance.{h,cpp}` | Worker thread, task deque, host service table, staging buffer. |
| `src/core/host.{h,cpp}` | Host state, routing, generations, command queue, reload. |
| `src/core/plugin_loader.h`, `plugin_loader_posix.cpp` | `dlopen`, `dlsym`, ABI version check. |
| `src/core/wake.h`, `wake_linux.cpp`, `wake_pipe.cpp` | Wakeup descriptor: `eventfd` on Linux, a self-pipe elsewhere. |
| `src/core/lock.h`, `lock_posix.cpp` | Runtime directory and singleton `flock`. |
| `src/core/ipc.h`, `ipc_posix.cpp` | IPC thread and client. |
| `src/core/spawn.h`, `spawn_posix.cpp` | Detached child start. |
| `src/plugins/builtin/builtin.{h,cpp}` | `quit` and `reload` descriptors. |
| `src/ui/main.cpp` | Role dispatch; the client path never creates a `QGuiApplication`. |
| `src/ui/app.{h,cpp}` | Host wiring, wakeup notifier, window show and hide, focus loss. |
| `src/ui/key_filter.{h,cpp}` | Window event filter, Alt tap. |
| `src/ui/result_model.{h,cpp}` | Flat row model and view sink implementation. |
| `src/ui/theme.{h,cpp}` | Metrics and colors singleton. |
| `src/ui/query_binder.{h,cpp}` | Query text behavior type. |
| `src/ui/image_provider.{h,cpp}` | Asynchronous image provider. |
| `src/ui/x11_activate.h`, `x11_activate_xcb.cpp`, `x11_activate_none.cpp` | Window activation, selected by `KBD_LAUNCHER_X11`. |
| `src/ui/qml/*.qml` | `main`, `section_header`, `list_row`, `grid_row`, `action_menu`, `footer`. Each file's PascalCase type name comes from `QT_QML_SOURCE_TYPENAME`. |
| `test/core/*_test.cpp` | One test file per core module. |
| `test/ui/*_test.cpp` | Model, key filter, QML source rules. |
| `test/plugins/*_test.cpp` | Bundled plugins, loaded through the real loader. |
| `cmake/` | Auxiliary CMake files. |
| `libs/` | Bundled dependencies as git submodules. |
| `build/` | Build output, one subdirectory per CMake preset. |

## Build

- `find_package(Qt6 6.9 REQUIRED COMPONENTS Gui Qml Quick)`, then `qt_standard_project_setup(REQUIRES 6.9)`. The QML files form a `qt_add_qml_module` on the `kbd_launcher` executable, compiled ahead of time by `qmlcachegen`.
- `KBD_LAUNCHER_X11` is an option that defaults to on for Linux and the BSDs and to off elsewhere. When it is on, the build requires `xcb` through `pkg_check_modules(IMPORTED_TARGET)` and defines `KBD_LAUNCHER_X11`.
- With `KBD_LAUNCHER_X11` on, `main()` forces the xcb platform (see child processes) and activation uses `x11_activate_xcb.cpp`. With it off, Qt picks its default platform and activation is just `requestActivate`. The xcb code has no XWayland-specific path and behaves the same on a real X server.

## Dependencies

| Library | Source | Use | Configuration |
|---|---|---|---|
| Qt 6.9+ | System | GUI. | `Gui`, `Qml`, `Quick`. |
| fmt | Submodule | String formatting. | Exceptions and locale disabled. |
| rapidyaml | Submodule | `config.yaml` parsing. | Standalone mode with its vendored `c4core`; default callbacks without exceptions. |
| PCRE2 | System, `libpcre2-8` via `pkg_check_modules` | `regex` triggers. `std::regex` throws, and POSIX `regex.h` has no `\S`. | Works with and without JIT support. |
| xcb | System, optional | Window activation. | Only with `KBD_LAUNCHER_X11`. |

- Submodules are added with `add_subdirectory(... EXCLUDE_FROM_ALL SYSTEM)` and built with exceptions disabled.
- The rapidyaml error callback must not return. A dedicated parse function calls `std::setjmp` and passes the jump context to the parser through the callback `user_data`; the callback stores the message and location and calls `std::longjmp`. Only trivially destructible locals may exist between the `setjmp` and the parse call.
- Parser and tree memory goes through allocator callbacks backed by a per-parse arena. A `longjmp` out of the parser therefore leaks nothing, because the arena is released as a whole.
- Converting the tree into the config struct happens outside the guarded region. It uses only the checking accessors (`find_child`, `is_map`, `is_seq`, `has_val`), so rapidyaml's error callback never fires while host objects with destructors are alive. Unknown keys, wrong types and nested mappings are reported from there with line numbers, which come from parser locations.

## Event integration

- All host logic runs on the Qt main thread. Core never blocks on anything there except `destroy`.
- Core exposes a single wakeup descriptor (`host_wake_fd`) and its handler (`host_on_wake`). `src/ui` wraps it in one `QSocketNotifier`, and core tests drive it with `poll()`.
- Workers and the IPC thread signal the descriptor only when an atomic pending flag goes from clear to set. The handler clears the flag, then runs the queued IPC commands in arrival order, then drains the pushes, image updates and layout changes. One wakeup therefore coalesces all pending updates into one display update.
- Draining hands the changes to a C++ sink interface implemented by `src/ui`, which converts them for the list model.

## IPC

- A dedicated `std::thread` owns the listen socket. It `poll`s the listen socket together with a shutdown descriptor, accepts a connection, checks the peer uid, and reads one line with a 500 ms deadline. Connections that time out or send an over-long or malformed line get no command.
- A parsed command goes into the command queue along with a reply slot. The IPC thread waits on the slot's condition variable, writes the reply line and closes the connection.
- `quit` fills its reply slot before teardown begins. Teardown signals the shutdown descriptor and joins the IPC thread once it has written that reply.
- The client side connects, writes the command, and blocks on the reply with no timeout, because `reload` waits for every instance's `destroy`.

## Plugin ABI

- `src/core/plugin_abi.h` is one plain C header that compiles as C and as C++. Plugins include it and do not link against core.
- C names carry the `kbl_` prefix. Integer types come from `<stdint.h>` and `<stddef.h>`.
- Enumerated values are anonymous `enum` constants stored in `uint32_t` fields, since C leaves the size of an enum type to the compiler. Action kinds start at 1, which makes a zero-initialized action invalid.
- `create(host, instance, &state)` returns false to disable the instance. Every other call takes the plugin's `void *state`; the plugin keeps the host table and the `kbl_instance *` token from `create`. The host defines `struct kbl_instance`.
- `abi_version` stays the first descriptor field in every version.
- A C translation unit in the tests implements a plugin, which keeps the header compiling as C11 and checks layout agreement.
- Strings cross as `kbl_str { const char *ptr; size_t len; }`. An empty string means the field is absent.
- Host-to-plugin strings point into `std::string` storage, which provides the terminator. Absent ones point to a static `""`.
- The spec limits are `KBL_MAX_*` constants in the ABI header. Staging checks every length and count against them before any allocation, and computes sizes only from checked values.
- Each library exports `kbl_plugin_entry`, which returns the static descriptor. A config base name `foo` resolves to `foo.so` in `plugin_paths`. Bundled plugins are `MODULE` targets with `PREFIX ""`.
- `setting(token, key, index, kbl_str *out)` returns a scalar at index 0, or a list element by index. It returns false past the end.
- `push_items(token, generation, const kbl_item *items, uint32_t count)` takes an item array. Each item points to its own `kbl_action` array, and the first action is the default. `args` holds the argv for `spawn` and exactly one element for every other kind. `cwd` applies to `spawn` only.
- The host copies a batch before `push_items` returns.
- `kbl_action` has a `flags` field; `KBL_ACTION_SENSITIVE` applies to `copy`.
- `invoke` returns a disposition enum. `follow_up(token, const kbl_action *)` copies the action into the instance's pending follow-up slot, and the host consumes that slot after `invoke` returns. The plugin can therefore wipe a secret payload right after the call.
- The descriptor carries `id`, `name` and `description` as `kbl_str`.
- Builtin sources implement the same descriptor and run on the same worker machinery. Their `invoke` reaches `quit` and `reload` through a control table that the host passes to builtin `create`.

## Instance workers

- Each instance owns one `std::thread` plus a task deque guarded by a `std::mutex` and a `std::condition_variable`.
- Enqueuing a `query` replaces a queued `query` in place and drops queued `visible` tasks of older generations. Enqueuing a `visible` replaces a queued `visible`. A `visible` never runs while a `query` is queued ahead of it.
- Each instance has an `std::atomic<u64>` holding its current generation, with 0 meaning none. "Is canceled" compares against it without taking a lock. `wait` blocks on a per-instance condition variable with a deadline. The variable is notified whenever the current generation changes, including when `destroy` cancels it.
- Pushes, image updates and layout changes go into a per-instance staging buffer under its own mutex. The cap, item validation and duplicate-key detection run at staging time, which bounds memory before the main thread drains. Updates whose generation no longer matches are dropped at drain time.
- `destroy` is the last task. The main thread joins the worker afterwards.

## Routing and results

- Triggers are compiled when the config loads. `prefix` keeps the pattern bytes. `regex` compiles with `PCRE2_UTF | PCRE2_ANCHORED | PCRE2_ENDANCHORED | PCRE2_MATCH_INVALID_UTF`, then tries `pcre2_jit_compile` and ignores the result, since `pcre2_match` uses JIT code only when it exists. An invalid pattern is a config error that reports the PCRE2 offset.
- Each regex trigger owns its match data, created at load. Matching runs on the main thread only.
- A query change increments the host-wide generation counter. Every instance whose first matching trigger selects it gets the new generation and a `query` task. Its match context carries copies of the query and its captures, with unset groups as empty strings. Every other instance with a current generation is set to 0 and its section is dropped.
- Core keeps one section per instance: generation, layout, items, and a key-to-index map for `set image` and selection tracking.
- Selection lives in core. Navigation takes the section list and the grid column count, which `src/ui` derives from the window width and `Theme` cell metrics. That keeps spec 7.4 and 7.5 testable without Qt.
- `src/ui` flattens sections into header, list and grid rows. A grid row exposes its cells as a `QVariantList` of maps, which a `Repeater` consumes through plain references. An image update emits `dataChanged` for the affected row only.
- After every scroll, resize or row change, `src/ui` computes the visible keys of each instance from `contentY`, with a margin of one viewport height. Core enqueues `visible` only when an instance's key set actually changed.

## Child processes

- With `KBD_LAUNCHER_X11` on, `main()` does the following before `QGuiApplication` is created and before any thread starts. It snapshots the platform variables it overrides (`QT_QPA_PLATFORM`) with `std::getenv`, recording each original value or that it was unset, then sets `QT_QPA_PLATFORM=xcb`.
- A child's `envp` is the current environment with every snapshotted variable restored to its original value, or left out if it was unset.
- The parent builds `envp` and argv and resolves the executable against `PATH` before `fork`. After `fork`, only async-signal-safe calls are made: `setsid`, a second `fork`, `chdir`, `open("/dev/null")`, `dup2`, closing all descriptors above 2, then `execve`. The intermediate child `_exit`s and the parent reaps it right away.
- `open` resolves to `xdg-open <target>` and is started the same way.

## UI

- The GUI uses Qt Quick without `QtQuick.Controls`, so no platform `QStyle` takes part in rendering.
- QML files only declare the GUI. Bindings are limited to literals, enum values and plain property references. There are no operators, functions, signal handlers or `.js` imports. Every derived value, such as a background, an opacity or a menu position, comes from C++ as a model role or property.
- A C++ event filter on the window handles every key event. Only text editing reaches the `TextInput`.
- An Alt tap is an `Alt` press followed by its release with no other key press, mouse press or focus change in between. Auto-repeat events are ignored, and `AltGr` never counts.
- C++ behavior types declared in QML (for example `QueryBinder { target: input }`) connect to item signals through the meta-object system, replacing signal handlers.
- Results are a flat C++ list model whose rows are section headers, list items or grid rows. A single `ListView` picks the delegate per row kind with `DelegateChooser` from `QtQml.Models`.
- No QML file or C++ code sets a font family. Qt's default application font, which comes from fontconfig, is used everywhere, and the theme only varies size, weight, letter spacing and capitalization relative to it.
- Metrics and colors come from a C++ theme singleton. Row heights are fixed per row kind, so C++ derives scroll positions, visibility hint sets and the action menu anchor from `contentY` alone.
- The action menu shadow uses `MultiEffect`.
- Images are loaded by an asynchronous image provider that resolves absolute paths and icon theme names.
- The window is a frameless `Qt::Tool` window that stays on top. On show, C++ centers it horizontally on the `QGuiApplication::screenAt(QCursor::pos())` screen, with its top edge at `window.top` times the height of that screen's `availableGeometry()`, then calls `show`, `raise` and `requestActivate`. With `KBD_LAUNCHER_X11` on, it also sends `_NET_ACTIVE_WINDOW` to the root window with source indication 2, through `QNativeInterface::QX11Application`.
- The window hides when `QWindow::activeChanged` reports that it lost activation.
- A test rejects `.qml` files containing `function`, `on<Signal>:` handlers or `.js` imports.
