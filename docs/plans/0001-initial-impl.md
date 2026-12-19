# keyboard-launcher: initial implementation

Revision 39, 2026-12-19. Specification: [`0001-initial.md`](0001-initial.md). UI mockup: [`0001-initial-mockup.html`](0001-initial-mockup.html).

Breaking ABI changes are allowed until v1. `plugin_abi.h` keeps version 1 and bundled plugins are rebuilt alongside the host.

- Threading uses `std::thread` and `std::atomic`. `std::jthread` and stop tokens are not used.

## Module boundaries

- `src/core` holds the host logic, including the plugin system, and is free of Qt.
- `src/plugins/<name>` holds the bundled plugin libraries and is free of Qt.
- `src/builtins` holds the privileged plugins, linked into the host as the static `kbd_launcher_builtins`, and is free of Qt.
- Bundled plugin libraries include `plugin_abi.h` and may also use the header-only `core/types.h` and the inline helpers of `core/str.h`. They link no core library. Out-of-tree plugins get `plugin_abi.h` alone.
- `src/ui` is the Qt GUI application, with `src/ui/main.cpp` as the Qt entry point. It is the only module that converts between Qt and C++ types.
- Core does not depend on `builtin`. `main()` passes the privileged plugins, `builtin` among them, to `config_load` and to the host, which uses them on every reload.

## Source tree

| Path | Contents |
|---|---|
| `src/core/host.{h,cpp}` | Reload, activation. |
| `src/core/yaml_doc.h` | Plugin YAML documents, implemented in `config_yaml.cpp` next to the guarded parse and the rule pass the configuration shares. |
| `src/core/i18n.{h,cpp}` | Qt-free translation lookup, plural selection and placeholder substitution. The lookup finds nothing until catalogs exist. |
| `src/core/filter.{h,cpp}` | `filter_match` and `filter_rank`, which are the `kbl_host` entries themselves. `help` calls `filter_match` directly. |
| `src/core/catalog.{h,cpp}` | Instance list that `help` reads, shared with privileged plugins. |
| `src/core/privileged.{h,cpp}` | Privileged plugin interface, claim lookup and the empty-rest rule. Core only, outside the plugin ABI. |
| `src/core/example_config.{h,yaml}` | `--print-example-config` text and its header. `cmake/example_config.cmake` joins the header with the `example.yaml` snippet of every built plugin in rank order and embeds the result as a generated core source. |
| `src/core/spawn.h`, `spawn_posix.cpp` | Detached child start. |
| `src/core/spawn_open_xdg.cpp` | `open` handler argv on Linux and the BSDs. |
| `src/builtins/builtin.{h,cpp}` | The privileged plugin serving `builtin` and its `help`, `quit` and `reload` commands. |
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

- `main()` loads the configuration before creating `QGuiApplication` and sets `QT_QPA_PLATFORM` to `interface.backend` unless it is `auto`. A failed load leaves the compiled-in default `INTERFACE_BACKEND_DEFAULT`. The host links no X11 library itself. Qt's xcb platform does all window management, with no XWayland-specific path.

## Event integration

- All host logic runs on the Qt main thread. Core never blocks on anything there except `destroy`.
- `App` converts the section changes of `HostSink` for the list model, rebuilds it on `instances_replaced` and applies `query_replaced` to the `TextInput`.
- Focus loss hides the window. `host_window_visible` then reports it to the host like any other visibility change.

## Configuration parsing

rapidyaml's error callbacks must not return, so with exceptions off the parse guard `longjmp`s out of an arena-backed parser. That skips destructors, restricts the guarded region to trivially destructible locals, and makes TSan abort on musl, whose unmangled `jmp_buf` stack pointer TSan misreads. A later replacement is either a C YAML parser with status returns, such as libyaml, or a softfork of rapidyaml whose parser propagates errors as return values. Either one removes the guard and the arena.

## Plugin ABI, host side

- Privileged plugins run on the same worker machinery as library plugins. `instance_params` carries either a `kbl_plugin` or a `privileged_plugin` plus the `config_instance` its `create` receives, and the worker converts dispositions only for `kbl_plugin`. They reach the host through C++ functions in `instance.h` taking the instance token: one per host service, sharing the staging code of the `kbl_host` entries, plus `instance_request`, called during `invoke` or `submit`, which returns a quit or reload request with the invoke result, and `instance_catalog`, which returns the `Catalog` the host fills on every load and updates on create failures.
- A covered `plugin` value keeps its settings as `config_instance::settings_doc`, built from the configuration's tree by the same copy as plugin YAML documents, which keeps configuration file lines. `config_validate` prefixes the plugin's instance-relative messages with `instances[<i>].`.
- `host_params::static_plugins` loads linked-in descriptors under plain base names after privileged claims and before `plugin_paths`. It serves the host test fixtures.

## Translation

- Host diagnostics become message templates with named arguments instead of formatted strings: config conversion and validation, plugin loader reasons, and `instance <name>: <reason>` in `host.cpp`. The host stores them unrendered, logs them and sends them over IPC rendered in the source language, and `src/ui` renders them through `i18n_translate` when shown. Nested texts such as the expected-value descriptions in `config_yaml.cpp` are translated before they become arguments, while third-party messages (PCRE2, rapidyaml) stay as delivered.

## Buffer and SVG images

- `plugin_abi.h`: `typedef struct kbl_image { uint32_t kind; kbl_str data; uint32_t width; uint32_t height; } kbl_image;` replaces `kbl_item::image` and `kbl_item::image_kind`. `set_image` becomes `(instance, generation, key, const kbl_image *image)`, a null `image` discarded and logged. Kinds renumber to `KBL_IMAGE_FILE = 1`, `KBL_IMAGE_BUFFER = 2`, `KBL_IMAGE_SVG = 3`, `KBL_IMAGE_ICON = 4`, `KBL_IMAGE_TEXT = 5`. New limits `KBL_MAX_BUFFER_IMAGE_SIDE = 1024`, `KBL_MAX_SVG_IMAGE_LEN = 1048576`, `KBL_MAX_IMAGE_PAYLOAD = 67108864`. The `kbl_str` comment notes that `kbl_image::data` of `buffer` and `svg` is bytes.
- `results.h`: `image_kind` gains `buffer` and `svg`. `item_image` gains `width`, `height` and a 64-bit content digest computed once at copy time. `ref` holds the payload. The cache key and the ready list use the digest for both kinds instead of the payload.
- `results_copy_image` takes `const kbl_image &`: no UTF-8 check and no string length limit for `buffer` and `svg`, side and exact length check for `buffer` before copying, length check for `svg`.
- `instance.cpp`: `instance_staging` counts accepted payload bytes per generation and resets with it. `stage_items` and `stage_image` check under the staging lock, since copying runs outside it, and drop and log what exceeds the quota.
- `image_provider.cpp`: `buffer` wraps the payload as `QImage::Format_RGBA8888`, converts to premultiplied and scales down on the decode pool, never up. `svg` goes through `QImageReader` on a `QBuffer` with format `svg` on the decode pool, sized like an `svg` file. `lookup` gives the thumbnail area to `file`, `buffer` and `svg` in grid cells. `result_model.cpp` extends its ready check from `file` to the two new kinds.
- Bundled plugins, builtins and test fixtures: migrate every `item.image`, `item.image_kind` and `set_image` call to `kbl_image`. `str_setting_image` keeps its signature.
- `test/core/results_test.cpp`: `buffer` sides 0, 1024 and 1025, length one byte short and one long, `svg` at 1 MiB and one byte above, non-UTF-8 `svg` accepted, width and height ignored on other kinds.
- `test/core/instance_test.cpp`: quota reached exactly, then exceeded by a pushed item and by a `set_image`, with a smaller later payload still accepted, and a new generation starting from zero.
- `test/core/plugin_abi_c.c` and `plugin_abi_test.cpp`: follow the new struct and kind values.

## Routing and results

- Activation and `host_on_wake` share one action dispatch: `spawn` and `open` go to the spawn module, `copy` to `HostSink::clipboard_copy`, `set_query` to `host_set_query` plus `HostSink::query_replaced`, and `invoke` to `instance_invoke`. The dispatch reports whether the kind hides, and its caller hides. A drained `invoke_result` runs its follow-up through it, stops there after a `set_query`, and otherwise forces a new generation for the unchanged query on keep shown, which `host_set_query` skips, calls `instance_resume` and repeats the last visible keys on keep results, or hides through the sink.
- While `invoke` runs, `kbl_host::diagnostic` calls for the suspended generation are held in the instance staging, counted against the same limit, and travel in `invoke_result::diagnostics`. Only `resume_generation` in `host.cpp` applies them, through `results_apply` after a successful `instance_resume`.
- `src/ui` derives the grid column count for `host_navigate` from the window width and `Theme` cell metrics, and passes Left and Right to the `TextInput` when `host_navigate` returns false.
- `src/ui` flattens sections into header, list and grid rows. A grid row exposes its cells as a `QVariantList` of maps, which a `Repeater` consumes through plain references. An image update emits `dataChanged` for the affected row only.
- After every scroll, resize or row change, `src/ui` computes the visible keys of each instance from `contentY`, with a margin of one viewport height. Core enqueues `visible` only when an instance's key set actually changed.

## Child processes

- `main()` keeps the `env_snapshot` from its backend override. Spawn takes it from there through `host_params`.
- The parent builds the `char *` arrays for argv and `env_child_environment` and resolves the executable against `PATH` before `fork`. After `fork`, only async-signal-safe calls are made: `setsid`, a second `fork`, `chdir`, `open("/dev/null")`, `dup2`, closing all descriptors above 2, then `execve`. The intermediate child `_exit`s and the parent reaps it right away.
## UI

- The GUI uses Qt Quick without `QtQuick.Controls`, so no platform `QStyle` takes part in rendering.
- QML files only declare the GUI. Bindings are limited to literals, enum values and plain property references. There are no operators, functions, signal handlers or `.js` imports. Every derived value, such as a background, an opacity or a menu position, comes from C++ as a model role or property.
- QML files contain no user-visible text and no `qsTr`. C++ translates every window text and exposes it as a property or model role.
- A C++ event filter on the window and the menu window handles every key event. Only text editing reaches the `TextInput`. A key the menu window receives but doesn't own closes the menu and is sent on to the main window.
- An Alt tap is an `Alt` press followed by its release with no other key press, mouse press or focus change in between. Auto-repeat events are ignored, and `AltGr` never counts.
- The action menu is a `Qt::Popup` window with the main window as transient parent. On xcb that is an override-redirect window without a grab, so X focus and activation stay with the launcher. `QGuiApplication` forwards key events to it first, closes it on a press outside and on application deactivation. On Wayland it is a grabbing `xdg_popup`.
- The `ListView` is not interactive, since Qt Quick's wheel and drag handling animates. The event filter turns wheel events on the window into `contentY` changes clamped to the view's margins, using `QStyleHints::wheelScrollLines` and `Theme.list_row_height` or the event's pixel delta. Wheel events that reach the full-text label despite `Qt::WindowTransparentForInput` scroll the same way.
- The full-text label (`full_text.qml`, `label_place`, the label timer) is disabled: its QML file is out of the build, and its creation and timer connection are commented out. The footer's full-text block replaces it. `App` sets the block's texts, reads back their heights and passes the sum to `ResultModel::set_detail_height`. The model adds it to the footer's height up to the window's height cap and takes the rest from the `ListView`. A selection without a delegate in the view leaves the block as it is until the scroll that follows creates one.
- The event filter also owns every mouse button event on the window and the menu window, since QML may not declare handlers. It hit-tests the row with `ListView.indexAt` and the grid cell from the column metrics, and passes only left presses, moves and releases over the query input through, which also drops `TextInput`'s own middle-click paste. On the menu window, moves set the highlight and a left release runs the entry under the pointer.
- A left or right click acts on release, when the press and the release hit the same item.
- `Qt::Key_Menu` maps to `toggle_menu` like an Alt tap.
- A right click anchors the menu at the event's window position, mapped to global coordinates, and stores its offset to the item for following it. On Wayland, Qt places the `xdg_popup` relative to the parent surface, which keeps the anchor exact without any global cursor query.
- Middle-click paste inserts `QClipboard::Selection` at the `TextInput` cursor, which Qt serves from the primary selection on xcb and from the primary selection protocol on Wayland.
- A press outside the menu window is consumed, and the menu closes, on both platforms. Qt sends the window's pointer events to the active popup first, where the filter sees that press. It swallows the matching release on either window.
- The scroll indicator is a plain `Rectangle` in the right row margin, without `QtQuick.Controls`. `main.qml` binds the view's `originY` and `contentHeight` to the model next to `contentY`. Whether it shows comes from the model's exact content height, its place from the view's estimated extents, to which wheel scrolling also clamps.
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
- `ImageCache` decodes file images on a `QThreadPool` and icon theme names on the main thread, since `QIcon` is GUI thread only. Text images are painted on the main thread with `Theme.font_title` at a pixel size that fits `QFontMetricsF::height` and the advance into the square slot. A synchronous `QQuickImageProvider` serves finished images. The model's image source points at the fallback until the cache holds the decoded image, then emits `dataChanged` for the rows showing that reference. QML never binds on `Image.status`.
- The cache decodes at the fitted size and device pixel ratio, keyed by slot size, image kind and reference, and reports each image's own logical size, at which the delegates show it. `svg` and `svgz` count as vector images. The ratio comes from the window's `Expose` and `DevicePixelRatioChange` events while it is exposed, since a hidden Wayland window only guesses it. Decoded images beyond a 64 MiB budget are evicted least recently looked up first. A thumbnail size or pixel ratio change and every reload drop all images.
- The fallback glyph is a diamond outline painted with `QPainter`, with no asset and no Qt Svg dependency. Its color, size fraction and stroke are constants in `theme.cpp`.
- Grid file images fit the thumbnail area, every other grid image `Theme.grid_icon_size`, and list images `Theme.icon_size`.
- An unresolvable or undecodable reference is logged once and cached as failed until the next drop.
- Visibility hints are reported on a zero-interval single-shot timer after row, scroll and size changes, which coalesces them to one report per event loop pass.
- The window is a frameless `Qt::Tool` window that stays on top. On show, C++ centers it horizontally on the `QGuiApplication::screenAt(QCursor::pos())` screen, with its top edge at `window.top` times the height of that screen's `availableGeometry()` and the height of the current content, then calls `show`, `raise` and `requestActivate`. A hidden window is never resized: on xcb, a resize right after the unmap races with the window manager releasing the window, which then maps it at its old size. On xcb, `requestActivate` already sends `_NET_ACTIVE_WINDOW`.
- The window hides when `QWindow::activeChanged` reports that it lost activation.
- A test rejects `.qml` files containing `function`, `on<Signal>:` handlers or `.js` imports.
