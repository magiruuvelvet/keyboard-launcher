# keyboard-launcher: initial implementation

Revision 22, 2026-12-10. Specification: [`0001-initial.md`](0001-initial.md). UI mockup: [`0001-initial-mockup.html`](0001-initial-mockup.html).

Breaking ABI changes are allowed until v1; `plugin_abi.h` keeps version 1 and bundled plugins are rebuilt alongside the host.

- Threading uses `std::thread` and `std::atomic`; `std::jthread` and stop tokens are not used.

## Module boundaries

- `src/core` holds the host logic, including the plugin system, and is free of Qt.
- `src/plugins/<name>` holds the bundled plugin libraries and is free of Qt. `src/plugins/builtin` is the only exception.
- `src/ui` is the Qt GUI application, with `src/ui/main.cpp` as the Qt entry point. It is the only module that converts between Qt and C++ types.
- Core does not depend on `builtin`. `main()` passes the builtin descriptors to the host as a table keyed by id.

## Source tree

| Path | Contents |
|---|---|
| `src/core/host.{h,cpp}` | Reload, activation. |
| `src/core/catalog.{h,cpp}` | Instance list that `help` reads, shared with builtin workers. |
| `src/core/spawn.h`, `spawn_posix.cpp` | Detached child start. |
| `src/plugins/builtin/builtin.{h,cpp}` | `quit`, `reload` and `help` descriptors. |
| `src/ui/app.{h,cpp}` | Window placement and activation, focus loss, forwarding section, selection and query changes to the model. |
| `src/ui/clipboard.{h,cpp}` | CLIPBOARD ownership, sensitive clear timer, overwritten text buffer. |
| `src/ui/key_filter.{h,cpp}` | Event filter on the window and the menu window, Qt key conversion, wheel events. |
| `src/ui/keys.{h,cpp}` | Qt-free key commands and Alt tap tracking, compiled into the test binary. |
| `src/ui/menu_place.{h,cpp}` | Qt-free action menu placement, compiled into the test binary. |
| `src/ui/menu_model.{h,cpp}` | Action menu rows, highlight and size. |
| `src/ui/result_rows.{h,cpp}` | Qt-free flattening of sections into header, diagnostic, list and grid rows, compiled into the test binary. |
| `src/ui/result_model.{h,cpp}` | List model over those rows, footer hints, viewport and window heights. |
| `src/ui/theme.{h,cpp}` | Colors, fonts and metrics singleton. Every tweakable value is one constant at the top of `theme.cpp`. |
| `src/ui/query_binder.{h,cpp}` | Query text behavior type. |
| `src/ui/image_provider.{h,cpp}` | Image cache, decode pool, image provider, fallback glyph. |
| `src/ui/qml/*.qml` | `main`, `section_header`, `diagnostic_row`, `list_row`, `grid_row`, `key_cap`, `footer`, `action_menu` (the menu window). Each file's PascalCase type name comes from `QT_QML_SOURCE_TYPENAME`. |
| `cmake/stdlib.cmake` | `KBD_LAUNCHER_STDLIB_FROM_QT`, on in the sandbox presets. |
| `test/core/*_test.cpp` | One test file per core module. |
| `test/ui/*_test.cpp` | Row flattening, key commands, menu placement, QML source rules. |
| `test/test_*.h` | Shared test helpers. |
| `test/plugins/*_test.cpp` | Bundled plugins, loaded through the real loader. |

## X11

- With `KBD_LAUNCHER_X11` on, `main()` forces `QT_QPA_PLATFORM=xcb`. The host links no X11 library itself; Qt's xcb platform does all window management, with no XWayland-specific path.

## Event integration

- All host logic runs on the Qt main thread. Core never blocks on anything there except `destroy`.
- `App` converts the section changes of `HostSink` for the list model, rebuilds it on `instances_replaced` and applies `query_replaced` to the `TextInput`.
- Focus loss hides the window; `host_window_visible` then reports it to the host like any other visibility change.

## Configuration parsing

rapidyaml's error callbacks must not return, so with exceptions off the parse guard `longjmp`s out of an arena-backed parser. That skips destructors, restricts the guarded region to trivially destructible locals, and makes TSan abort on musl, whose unmangled `jmp_buf` stack pointer TSan misreads. A later replacement is either a C YAML parser with status returns, such as libyaml, or a softfork of rapidyaml whose parser propagates errors as return values. Either one removes the guard and the arena.

## Plugin ABI, host side

- Builtin sources implement the same descriptor and run on the same worker machinery. They reach the host through two core functions outside the ABI, both taking the instance token: `instance_request`, called during `invoke`, returns a quit or reload request with the invoke result, and `instance_catalog` returns the `Catalog` the host fills on every load and updates on create failures.
- The help filter helpers live in `builtin.cpp` until a bundled plugin needs the same filter rule.
- `kbl_match` gains a `const bool *capture_set` array parallel to `captures`. `trigger.cpp` fills it from PCRE2's unset ovector pairs.
- The YAML services wrap the guarded parse in `config_yaml.cpp`: a `kbl_yaml_doc` owns the arena and the resolved tree, which makes freeing it one arena release. The duplicate key, UTF-8 and NUL checks move out of the config converter into a pass both callers share. Nodes are `uint32_t` tree ids with kind, count, child, key, scalar and line accessors. The instance tracks its live documents and frees the rest after `destroy`.

## Translation

- `kbl_host` gains `translate(kbl_instance *, const kbl_message *, char *out, size_t capacity)` returning `size_t`. `kbl_message` holds `context`, `singular`, `plural`, `uint64_t count`, `const kbl_arg *args` and `uint32_t arg_count`; `kbl_arg` is a `name` and `value` pair. `KBL_MAX_MESSAGE_ARGS` is 32.
- `src/core/i18n.{h,cpp}` holds the Qt-free lookup and substitution: `i18n_translate` takes the namespace, the message and an output `std::string`. Its lookup is a stub that finds nothing; the pattern parser validates and substitutes either way.
- The host and built-in namespace is a core constant; plugin instances use their descriptor id. The ABI service resolves the namespace from the instance token.
- Every window text goes through `i18n_translate`: the problems header in `diagnostics.cpp`, the footer and menu labels in `result_model.cpp`, the built-in item titles and action labels, `help` subtitles, and host diagnostics, which are logged before translation. `src/ui` converts the result with `ui_qstring`.

## Routing and results

- Activation and `host_on_wake` share one action dispatch: `spawn` and `open` go to the spawn module, `copy` to `HostSink::clipboard_copy`, `set_query` to `host_set_query` plus `HostSink::query_replaced`, and `invoke` to `instance_invoke`. A drained `invoke_result` runs its follow-up through it, or else forces a new generation for the unchanged query on keep shown, which `host_set_query` skips, or hides through the sink.
- `src/ui` derives the grid column count for `host_navigate` from the window width and `Theme` cell metrics, and passes Left and Right to the `TextInput` when `host_navigate` returns false.
- `src/ui` flattens sections into header, list and grid rows. A grid row exposes its cells as a `QVariantList` of maps, which a `Repeater` consumes through plain references. An image update emits `dataChanged` for the affected row only.
- After every scroll, resize or row change, `src/ui` computes the visible keys of each instance from `contentY`, with a margin of one viewport height. Core enqueues `visible` only when an instance's key set actually changed.

## Child processes

- `main()` keeps the `env_snapshot` from its xcb override; spawn takes it from there through `host_params`.
- The parent builds the `char *` arrays for argv and `env_child_environment` and resolves the executable against `PATH` before `fork`. After `fork`, only async-signal-safe calls are made: `setsid`, a second `fork`, `chdir`, `open("/dev/null")`, `dup2`, closing all descriptors above 2, then `execve`. The intermediate child `_exit`s and the parent reaps it right away.
- `open` resolves to the platform's handler argv and is started the same way. The handler lives in a platform source selected through `kbd_launcher_platform_sources`, one file shared by `LINUX` and `BSD` returning `xdg-open <target>`; `host.cpp` holds no platform code.

## UI

- The GUI uses Qt Quick without `QtQuick.Controls`, so no platform `QStyle` takes part in rendering.
- QML files only declare the GUI. Bindings are limited to literals, enum values and plain property references. There are no operators, functions, signal handlers or `.js` imports. Every derived value, such as a background, an opacity or a menu position, comes from C++ as a model role or property.
- QML files contain no user-visible text and no `qsTr`. C++ translates every window text and exposes it as a property or model role.
- A C++ event filter on the window and the menu window handles every key event. Only text editing reaches the `TextInput`; a key the menu window receives but doesn't own closes the menu and is sent on to the main window.
- An Alt tap is an `Alt` press followed by its release with no other key press, mouse press or focus change in between. Auto-repeat events are ignored, and `AltGr` never counts.
- The action menu is a `Qt::Popup` window with the main window as transient parent. On xcb that is an override-redirect window without a grab, so X focus and activation stay with the launcher; `QGuiApplication` forwards key events to it first, closes it on a press outside and on application deactivation. On Wayland it is a grabbing `xdg_popup`.
- The `ListView` is not interactive, since Qt Quick's wheel and drag handling animates. The event filter turns wheel events on the window into `contentY` changes clamped to the view's margins, using `QStyleHints::wheelScrollLines` and `Theme.list_row_height` or the event's pixel delta.
- The event filter also owns every mouse button event on the window and the menu window, since QML may not declare handlers. It hit-tests the row with `ListView.indexAt` and the grid cell from the column metrics, and passes only left presses, moves and releases over the query input through, which also drops `TextInput`'s own middle-click paste. On the menu window, moves set the highlight and a left release runs the entry under the pointer.
- A left or right click acts on release, when the press and the release hit the same item.
- `Qt::Key_Menu` maps to `toggle_menu` like an Alt tap.
- A right click anchors the menu at the event's window position, mapped to global coordinates, and stores its offset to the item for following it. On Wayland, Qt places the `xdg_popup` relative to the parent surface, which keeps the anchor exact without any global cursor query.
- Middle-click paste inserts `QClipboard::Selection` at the `TextInput` cursor, which Qt serves from the primary selection on xcb and from the primary selection protocol on Wayland.
- A press outside the menu window is consumed, and the menu closes, on both platforms. Qt sends the window's pointer events to the active popup first, where the filter sees that press. It swallows the matching release on either window.
- Navigation scrolls the selected row into view with `ListView.positionViewAtIndex(Contain)`, first for its section's header when it is the section's first item.
- The menu anchor comes from the selected delegate's scene geometry (`ListView.itemAtIndex`), mapped to global coordinates. `main.qml` binds `ListView.contentY` to the model's `content_y` with a `Binding`, whose change repositions the menu.
- C++ behavior types declared in QML (for example `QueryBinder { target: input }`) connect to item signals through the meta-object system, replacing signal handlers.
- Results are a flat C++ list model whose rows are section headers, diagnostics, list items or grid rows. A single `ListView` picks the delegate per row kind with `DelegateChooser` from `QtQml.Models`.
- No QML file or C++ code sets a font family. Qt's default application font, which comes from fontconfig, is used everywhere, and the theme only varies size, weight, letter spacing and capitalization relative to it.
- Metrics and colors come from a C++ theme singleton. Row heights are fixed per row kind, except diagnostic rows, whose height C++ computes with `QTextLayout`. C++ derives visibility hint sets from `contentY` and those heights.
- Font sizes are factors of the default application font's size. Row heights derive from the role fonts' metrics plus fixed paddings.
- Grid columns are as many cells of at least the minimum cell width as fit the window, stretched to fill the row. Thumbnails are 16:9.
- The model rebuilds the flat row list on every host change and replaces only the rows between the unchanged prefix and suffix, which keeps the view's scroll position. Rows reference host data by instance and index, and the selected position is taken over before rows change.
- QML reaches the model as the window's required `results` property, and `App` finds the binder through the window's `query_binder` property.
- The window and the action menu shadows use `MultiEffect`. The window is translucent and extends past the frame by the shadow margin, which placement and height subtract.
- `ImageCache` decodes absolute paths on a `QThreadPool` and icon theme names on the main thread, since `QIcon` is GUI thread only. A synchronous `QQuickImageProvider` serves finished images. The model's image source points at the fallback until the cache holds the decoded image, then emits `dataChanged` for the rows showing that reference. QML never binds on `Image.status`.
- The cache decodes at the fitted size and device pixel ratio, keyed by slot size and reference, and reports each image's own logical size, at which the delegates show it. `svg` and `svgz` count as vector images. The ratio comes from the window's `Expose` and `DevicePixelRatioChange` events while it is exposed, since a hidden Wayland window only guesses it. Decoded images beyond a 64 MiB budget are evicted least recently looked up first. A thumbnail size or pixel ratio change and every reload drop all images.
- The fallback glyph is a diamond outline painted with `QPainter`, with no asset and no Qt Svg dependency. Its color, size fraction and stroke are constants in `theme.cpp`.
- Grid file images fit the thumbnail area, every other grid image `Theme.grid_icon_size`, and list images `Theme.icon_size`.
- An unresolvable or undecodable reference is logged once and cached as failed until the next drop.
- Visibility hints are reported on a zero-interval single-shot timer after row, scroll and size changes, which coalesces them to one report per event loop pass.
- The window is a frameless `Qt::Tool` window that stays on top. On show, C++ centers it horizontally on the `QGuiApplication::screenAt(QCursor::pos())` screen, with its top edge at `window.top` times the height of that screen's `availableGeometry()` and the height of the current content, then calls `show`, `raise` and `requestActivate`. A hidden window is never resized: on xcb, a resize right after the unmap races with the window manager releasing the window, which then maps it at its old size. On xcb, `requestActivate` already sends `_NET_ACTIVE_WINDOW`.
- The window hides when `QWindow::activeChanged` reports that it lost activation.
- A test rejects `.qml` files containing `function`, `on<Signal>:` handlers or `.js` imports.
