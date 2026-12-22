# keyboard-launcher: initial specification

Revision 58, 2026-12-20. [`0001-initial-impl.md`](0001-initial-impl.md) is the implementation part. [`0001-initial-mockup.html`](0001-initial-mockup.html) is the UI mockup.

Before the v1 release, the plugin ABI can change incompatibly and its version stays 1. The increment rule of section 10.1 applies from v1 on.

## 1. Scope

keyboard-launcher is a resident, keyboard-driven launcher for Linux desktops. One long-lived host process owns the window, the configuration and all loaded plugins. A short-lived client invocation of the same executable controls the host over IPC. Window managers and compositors bind the client command to keys. The host doesn't register global shortcuts.

The host doesn't contain domain-specific logic. Plugin instances produce all results, and trigger rules in the configuration select the instances. The built-in sources of section 9 are the only exception.

## 2. Terminology

| Term | Meaning |
|---|---|
| host | The resident process that owns the window, the configuration and the plugins. |
| client | A transient invocation that sends one IPC command to the host. |
| plugin | A shared library that implements the plugin ABI (section 10). |
| instance | One configured activation of a plugin with a unique name. A plugin can have multiple instances. |
| trigger | A match rule of an instance. |
| query | The current input text. |
| generation | A monotonically increasing counter. The host increments it on every query change and on every re-run of the unchanged query. |
| section | The ordered set of items from one instance for one generation. |
| item | One selectable result. |
| action | One operation of an item. |

## 3. Process model

### 3.1 Invocation

| Command line | Role | Behavior |
|---|---|---|
| `keyboard-launcher` | host | Acquire the singleton lock and start the resident process. Exit with 1 if another process owns the lock. |
| `keyboard-launcher toggle` | client | Show the window if hidden, hide it if shown. |
| `keyboard-launcher show` | client | Show the window, clear the query, focus the input. No-op if shown. |
| `keyboard-launcher hide` | client | Hide the window and clear the query. No-op if hidden. |
| `keyboard-launcher reload` | client | Reload the configuration and all instances (section 8.3). |
| `keyboard-launcher quit` | client | Terminate the host cleanly. |
| `keyboard-launcher --print-example-config` | none | Write an example configuration to stdout (section 8.4). |

The client exits with `0` for success, `1` when a host isn't running, `2` for usage errors, and `3` when the host reports an error or the exchange fails after connecting. It writes diagnostics to stderr, one per line. A missing socket file or a socket file without a listener means that a host isn't running.

`SIGINT` and `SIGTERM` terminate a running host cleanly, like `quit`, with exit code `0`. During teardown, a further signal has the signal disposition from host start. It can therefore end a teardown that a plugin's `destroy` blocks. If the parent process ignored a signal at host start, the host continues to ignore it.

### 3.2 Singleton lock

- The runtime directory is `$XDG_RUNTIME_DIR/keyboard-launcher/`, with `/tmp/keyboard-launcher-<uid>/` as the fallback. The host creates it with mode `0700` and applies the checks of the temporary root (section 6.2).
- Relative values of `XDG_RUNTIME_DIR`, `XDG_CONFIG_HOME`, `XDG_CACHE_HOME` and `TMPDIR` count as unset. `~` means `$HOME`, with the user database entry as the fallback. The host exits non-zero if both fail to provide an absolute path.
- The host takes an exclusive advisory lock (`flock`) on `lock` inside the runtime directory for its whole lifetime. The kernel releases the lock on every exit, including crashes. A stale lock is therefore impossible.
- After the host acquires the lock, it removes any existing `socket` file and binds a new one. A socket file is always stale if a process doesn't own the lock.

### 3.3 IPC protocol

- The transport is a Unix stream socket at `<runtime dir>/socket` with mode `0600`.
- The host rejects connections with a peer uid (`SO_PEERCRED`) that differs from its own uid.
- Each connection transfers exactly one request and one response, then closes.
- A request is one line: a command word from section 3.1, terminated by `\n`. The encoding is UTF-8. The maximum length is 4096 bytes including the `\n`.
- The host closes the connection without a response when the request line is incomplete after 500 ms, is too long, is not UTF-8, or has further bytes after it.
- A response is either `ok\n`, or `error <count>\n` followed by `<count>` diagnostic lines, each terminated by `\n`. `<count>` is a decimal number of at least 1. The host escapes control bytes inside a diagnostic as `\xNN`, so each diagnostic is one line.
- Unknown commands return `error 1` with the diagnostic `unknown command`.
- The host processes commands in arrival order on its main thread.
- The host responds to `quit` with `ok` before teardown starts. A command without a response at host shutdown gets `error 1` with `host is shutting down`. The client waits for the response without a timeout, since `reload` waits for every instance's `destroy`.

## 4. Display platform

- `interface.backend` (section 8.2) selects the display platform. `xcb` runs the host as an X11 client, through XWayland in a Wayland session. `auto` uses the selection of the UI toolkit. X11 permits the host to place, raise and focus its own window. Wayland doesn't permit this for ordinary clients. `xcb` is therefore the default on Linux and the BSDs.
- The host reads the backend once at startup. A reload doesn't change it. A new value applies after a host restart.
- If the configuration is invalid at startup, the host still uses the value of `interface.backend`, unless that key is invalid or the file has a YAML syntax error. The window on that backend shows the errors (section 8.3).
- The window is undecorated and stays above other windows. Taskbars and pagers don't list it.
- On show, the host centers the window horizontally on the screen that contains the pointer and sets the keyboard focus to the window. The top edge is at the configured fraction of the screen's available height (`window.top`, section 8.2). The top edge doesn't move when the height changes.
- The window hides on focus loss, unless `window.hide_on_focus_loss` (section 8.2) is false. With a non-zero `window.hide_on_focus_loss_delay_ms`, the window hides after that many milliseconds without focus. If it regains focus before that, it stays shown.
- The window has a fixed width. Its height depends on the content up to a configured maximum. Above the maximum, the result area scrolls.
- While the content is taller than the result area, a scroll indicator is visible at the right edge of the area. The ratio of its length to its track is the visible fraction of the content, with a minimum length. Its position corresponds to the scroll offset: it is at the top of the track at the first scroll position and at the bottom at the last. It doesn't accept pointer input.
- All text uses the default font family of the system font configuration. The font families in the mockup are placeholders.
- The UI doesn't contain cosmetic animations such as fades, slides, smooth scrolling or animated transitions. State changes render in the next frame.

## 5. Child processes

These rules apply to all processes that the host starts (actions of kind `spawn` and `open`, section 6.3).

- The child is fully detached. It has a new session, is not a child of the host after startup (double fork or equivalent), has stdin, stdout and stderr bound to `/dev/null`, and doesn't inherit other file descriptors.
- The working directory is the action's `cwd` if present, else `$HOME`. A `cwd` that is not an absolute path to a directory is a start failure.
- A program name that contains `/` is a path. A relative path resolves against the working directory. The host searches any other name in the `PATH` of the child's environment, or in the system default search path if `PATH` is unset. The search skips relative `PATH` elements, including empty ones.
- The environment is the environment from host start. For variables that the host changes on itself to force its display platform, the child gets the original value, or an unset variable if the variable was originally unset. In a Wayland session, applications therefore use their native backend unless the user's environment overrides it.
- The host doesn't wait for, track or reap the program, except as required for detaching.
- The host logs a start failure. It doesn't report the failure to the plugin.

## 6. Data model

### 6.1 Item

| Field | Required | Meaning |
|---|---|---|
| key | yes | Opaque string, unique within (instance, generation). Identity for selection and image updates. |
| title | yes | Primary text. |
| subtitle | no | Secondary text. |
| image | no | Image reference (section 6.2). |
| highlight | no | Boolean, false when absent. Marks the item visually within its section. Visible only when the configuration enables it (section 7.3). |
| completion | no | Query text that Tab applies (section 7.4). |
| actions | no | Ordered list of actions. The first is the default. The user can't activate an item without actions. |

Strings are UTF-8.

### 6.2 Image reference

An image reference has an explicit kind, a payload, a width and a height. Only `buffer` uses the width and height. The kinds are:

- `file` is an absolute path to an image file in a format that the host can decode.
- `buffer` is an in-memory image in `RGBA8` with straight alpha: four bytes per pixel in the order red, green, blue, alpha, rows top to bottom without padding. Width and height are each between 1 and the side limit of section 10.8. The payload is exactly width × height × 4 bytes.
- `svg` is an SVG document as raw XML. The host passes it to its toolkit without validation. If the toolkit can't render the document, the host shows the fallback image.
- `icon` is a freedesktop icon theme name.
- `text` is a short UTF-8 text (limit in section 10.8), typically one grapheme cluster. The host draws it as a glyph.

The host decodes, scales and caches images. `buffer` and `svg` payloads are bytes. The UTF-8 rule and the string length limit don't apply to them. Section 10.8 defines their limits.

- The host draws a `text` image as one line in the theme's text color with the window font and the platform's font fallback, centered in its slot. The line height equals the slot's height. The host reduces it if the text is too wide. The host doesn't check whether the installed fonts cover the text.
- The host shows its fallback image for an item without an image, with an image that the host can't resolve or decode, or with an image that the host is still decoding. The fallback is the same generic outlined glyph in a dim theme color for every plugin, on the row or cell background without a filled area.
- The host doesn't distinguish a pending image from an absent one. A plugin with late images pushes its own pending image first, typically an icon theme name, and replaces it with `set image`. A plugin without per-item images can push one plugin-wide image, such as a logo, on every item.
- Images have their original aspect ratio, are fully visible and are centered in their slot. The rest of the slot is blank. A `file`, `buffer` or `svg` image in a grid cell can use the whole thumbnail area. All other images use the icon size of their layout. The host doesn't scale a raster file image or a `buffer` image above its own size. Vector files, `svg` images and text images scale to any size.

The host provides each instance with a private, writable directory for derived files such as thumbnails. The configuration selects its kind per instance (`private_dir`).

| Kind | Location | Lifetime |
|---|---|---|
| `temporary` (default) | `${TMPDIR:-/tmp}/keyboard-launcher-<uid>/instances/<name>/` | The host creates it empty before `create` and removes it recursively after `destroy` returns. Every temporary directory is therefore empty after a reload. |
| `persistent` | `${XDG_CACHE_HOME:-~/.cache}/keyboard-launcher/<name>/` | The host creates it if missing and doesn't remove it. It remains after reloads and restarts. |

- `<name>` is the instance name. The directory is exclusive to that instance for the instance's lifetime.
- The instance owns the contents. The host only guarantees that the directory exists when it calls `create`.
- At startup, after the host acquires the singleton lock, it removes the whole `instances/` subtree of the temporary root. This removes files from a crashed host.
- The host creates the temporary root with mode `0700`. Since `/tmp` is shared, the host rejects a root that is a symlink, has a different owner uid, or has any group or other permission.
- The host deletes only inside the temporary root and doesn't delete the root itself. A removal doesn't follow symlinks and doesn't cross filesystem boundaries.
- A persistent directory is a cache. The user can delete it at any time, and plugins must regenerate missing contents. After the user renames or removes an instance, its old persistent directory remains. The host doesn't track or remove such directories.

### 6.3 Action

Every action has a `label` and a `kind`. The kinds are:

| Kind | Payload | Effect | Window after |
|---|---|---|---|
| `spawn` | `argv` (non-empty), optional `cwd` | Start a detached process per section 5, without a shell. | hidden |
| `open` | path or URL | Open with the desktop's default handler, started per section 5. | hidden |
| `copy` | text, optional `sensitive` flag | Place the text on the CLIPBOARD selection as `text/plain;charset=utf-8`. | hidden |
| `set_query` | text | Replace the query with the text, cursor at the end. | shown |
| `invoke` | opaque action id | Call the owning instance (section 10.6). | per plugin's return value |
| `prompt` | opaque action id, prompt text | Start prompt mode (section 7.7), then pass the input text to the owning instance (section 10.6). | per plugin's return value |

- The default handler is platform-specific. On Linux and the BSDs it is `xdg-open` with the path or URL as its only argument.
- When the window hides after an action, the host clears the query.
- The host remains the clipboard owner after a `copy`, as X11 clipboard semantics require. The content is lost when the host exits, unless a clipboard manager has a copy.
- A `sensitive` copy also provides the target `x-kde-passwordManagerHint` with content `secret`. This target instructs clipboard managers not to record the text. After `clipboard.sensitive_clear_seconds`, the host releases the selection if it still owns it with that content. The host overwrites its copy of the text in memory once it no longer owns the selection.
- With a non-zero `clipboard.copy_hide_delay_ms`, the window stays mapped for that many milliseconds after a `copy` before it hides. It ignores key and click input during the delay. The host clears the query immediately, as on every hide.

## 7. Query routing and result presentation

### 7.1 Triggers

An instance has one or more triggers. The host evaluates them in declared order. The first matching trigger selects the instance for the current query.

| Match type | Matches when | Captures |
|---|---|---|
| `any` | The query is non-empty. | 0 is the full query. |
| `prefix` | The query starts with the pattern (byte-exact). | 0 is the full query, 1 is the remainder after the prefix. |
| `regex` | The pattern, in PCRE2 syntax, matches the full query (anchored at both ends). | 0 is the full query, 1..n are the groups. |

- An empty query doesn't select an instance and doesn't show results.
- A regex doesn't match if its evaluation fails, for example on a PCRE2 resource limit.
- The plugin receives a match context: the query, the index of the matching trigger, and its captures.
- Each capture is either set or unset. A regex group that didn't participate in the match is unset. A group that matched the empty string is set. Capture 0 and the prefix remainder are always set.
- A selected instance can return zero items. The host then doesn't render its section.

### 7.2 Order

- Section order equals instance order in the configuration. The host doesn't store a usage history and doesn't reorder sections.
- Item order within a section equals the order in which the instance pushed the items.
- The host enforces an item cap per section: the instance's `max_items` if set, otherwise `limits.items_per_section`. It discards items beyond the cap. The cap limits the cost per keystroke when a broad trigger matches thousands of candidates. Scrolling (section 4) is independent of the cap.

### 7.3 Sections and layout

- Each non-empty section renders a header with the instance title, followed by its diagnostics (section 7.6) and its items. A section with diagnostics counts as non-empty.
- A new generation immediately clears the sections of all instances, including instances that it doesn't select. The sections of selected instances fill as the new results arrive.
- A section has a `list` or `grid` layout. The plugin selects it per query. The default is `list`.
- `list` renders one row per item with image, title and subtitle.
- `grid` renders fixed-size cells with a large image and the title below it. The subtitle is optional and has a single line.
- An item's highlight is visible only when its instance has `show_highlights` enabled (section 8.2). Otherwise the host ignores it. The host doesn't report this setting to the plugin.
- A highlighted list row has a bar in the theme's accent color. The bar fills the space between the window's left edge and the row, adjacent to the row's selection background. A highlighted grid cell has a border in the accent color around the whole cell. Both remain visible on a selected item together with its selection background. Both dim with their item while the action menu is open.
- A highlight affects only the appearance. It doesn't affect order, selection, navigation, the item cap or the footer.

### 7.4 Keyboard and pointer input

| Key | Context | Effect |
|---|---|---|
| text input | any | Edit the query. Starts a new generation. |
| Up / Down | list section | Previous / next row. At a section boundary, Up selects the last item of the previous section and Down selects the first item of the next section. |
| Up / Down | grid section | Same column in the previous / next grid row, or the last cell of a shorter last row. Beyond the first / last grid row, same behavior as in list sections. |
| Left / Right | selection in grid section with more than one item | Previous / next cell. Continues across grid rows within the section and stops at its first and last cell. |
| Left / Right | otherwise | Move the text cursor. |
| Page Up / Page Down | any | First item of the previous / next section. |
| Enter | item selected | Run the item's default action. |
| Tab | item selected | Apply the item's `completion` as `set_query` if present. A completion equal to the query re-runs it as a new generation. |
| Alt (tap), Menu | item selected | Toggle the action menu. |
| Ctrl+U | any | Clear the entire query regardless of cursor position. Starts a new generation and closes the action menu. |
| Esc | action menu open | Close the action menu. |
| Esc | otherwise | Hide the window. |

- Prompt mode (section 7.7) replaces this table with its own keys.
- Navigation beyond the first or last item overall doesn't change the selection. Navigation scrolls the selected item into view.
- An Alt tap is a press and release of Alt without another key press in between. Alt as a modifier for another key is not a tap.
- The action menu opens for a selected item with at least one action. It lists all actions of the item in order, each with its label and kind, and highlights the first one. Up and Down move within the menu. Enter runs the highlighted action. Esc, an Alt tap or the Menu key closes the menu. Any other key, including text input, closes the menu and then has its usual effect.
- The action menu also closes when the selection moves to another item, when its item scrolls out of view, when the window hides, and on a pointer press outside the menu. A press outside the menu doesn't have another effect.
- The action menu is a popup window anchored to the selected item. It overlays the launcher window without moving items and can extend beyond the window's frame.
- When a key opens the menu in a list section, the menu's top edge is at the item's bottom edge and its left edge is at the item's text. In a grid section, the menu is beside the cell with the top edges aligned. It is on the right side if it fits inside the window, otherwise on the left side.
- When a right click opens the menu, its top left corner is at the pointer.
- A menu that would extend beyond the right or bottom edge of the screen moves left or up until it fits. When the result area scrolls or changes, the menu moves with its item at a constant offset.
- While the action menu is open, the host dims all other items, and the footer lists Enter to run the action and Alt, Menu or Esc to close the menu.
- A left click on an item selects it and runs its default action. A right click on an item selects it and opens its action menu at the pointer if it has at least one action.
- While the action menu is closed, pointer movement over an item without a pressed button selects the item, like keyboard navigation. Scrolling or result changes under a stationary pointer don't change the selection.
- In the action menu, the pointer highlights the entry below it, and a left click on an entry runs that action.
- A middle click anywhere in the window inserts the primary selection at the query's text cursor if `mouse.middle_click_paste` is enabled (section 8.2). Otherwise it doesn't have an effect, including inside the query input.
- Left presses and drags in the query input place the text cursor and select text. Other buttons, and clicks on a section header or on empty space, don't have an effect.
- The wheel scrolls the result area. A wheel notch immediately moves the result area by the desktop's configured lines per notch. One line is one list row. Devices that report a scroll distance move it by that distance. Pointer dragging doesn't scroll.
- Diagnostic rows (section 7.6) aren't selectable. Navigation skips them, and a click on one doesn't have an effect.
- With `mouse.pointer_events` disabled (section 8.2), the pointer only affects the query input and closes the action menu. Left presses and drags in the query input work as above. A middle click with press and release on the query input pastes if `mouse.middle_click_paste` is enabled. Hover, clicks on items and menu entries, and the wheel don't have an effect. A press outside the open action menu still closes it, without another effect.
- While at least one row is visible and the action menu is closed, a footer lists the applicable keys in this order: Enter with the label of the selected item's first action if it has actions, Tab if it has a completion, Alt and Menu if it has more than one action, and always Esc. The footer is absent without rows.
- A selected list item with a completion shows it next to the Tab key on its row, and the footer labels Tab "complete". If the completion equals the query, the row shows "re-run" instead, since the input already shows the query.
- For a selected grid item, the footer shows the completion next to Tab, since the cells are too small for it. The completion uses the remaining width of the footer, with an ellipsis in the middle if necessary. Its minimum width is the width of "complete". If the completion equals the query, the footer shows "re-run" instead.
- While the selected item's title or subtitle is elided in its row or cell, the footer shows the full title and subtitle in a block above the key legend. The block appears immediately, without animation, and also while the action menu is open. Otherwise the block is absent. It updates when the selection or the item's text changes, for both pointer and keyboard selection.
- The block has the window's width, with a line above it and a line between it and the key legend. Title and subtitle wrap at word boundaries, or at any position within a word longer than a line. Each shows at most 4 lines, and an ellipsis ends the last one if the text is longer. Every line has the line height of the window font at its size, including lines with glyphs from fallback fonts. The block's height therefore depends only on its line counts.
- The block increases the window height by its own height and doesn't cover rows. If the window is at `window.max_height`, the result area shrinks by the block's height instead, down to a minimum of zero. After a height change, the result area scrolls the selected item back into view.

### 7.5 Selection stability

- After each generation starts, the selection is in automatic mode. The host selects the first item of the first non-empty section, and the selection stays at that position as sections arrive.
- Explicit navigation switches to tracking mode. The selection stays on the (instance, key) identity while sections above it appear or grow. If the tracked item disappears, the selection returns to automatic mode.

### 7.6 Diagnostics

A diagnostic is one UTF-8 message with its own row style. It doesn't have actions. Its text wraps at the window width and is always fully visible.

- Host diagnostics are configuration errors and instance load failures (section 8.3). The host also logs each one.
- Host diagnostics render in a pinned section above all instance sections, for every query including the empty one. Its header is `<count> problem` or `<count> problems`. The section is absent without host diagnostics.
- Every load attempt replaces the host diagnostics. After a valid configuration, they contain the load failures of its instances. After an invalid configuration, they contain only the configuration errors, and the running instances don't change.
- Plugin diagnostics belong to an (instance, generation) pair. Plugins report them through a host service (section 10.3). They render at the top of the instance's section in report order, before its items, and disappear with the generation. They don't count toward the item cap.

### 7.7 Prompt mode

Prompt mode accepts one line of secret input for an instance, such as a passphrase, separately from the query.

- Activating a `prompt` action starts prompt mode. The host hides the query and the current generation but doesn't change them.
- The host clears the input, masks typed text and shows the action's prompt text as the placeholder. The result area shows only the owning section's header. The action menu and the footer's full-text block close.
- Prompt input doesn't become the query, doesn't start a generation and doesn't select an instance. Only the owning instance receives it, through `submit` (section 10.6).
- The host doesn't block input methods in prompt mode and doesn't handle them specially.
- Editing keys, keyboard paste and Ctrl+U work as in the query. A middle click pastes only if `mouse.middle_click_paste` is enabled. Navigation keys, Tab, an Alt tap and the Menu key don't have an effect.
- The footer lists Enter to submit and Esc to cancel.
- The maximum input length is the string length limit (section 10.8). The host ignores further input.
- Enter ends prompt mode, shows the hidden query and section again and submits the input, including empty input (section 10.6).
- Esc ends prompt mode and shows the unchanged query and section again. The host doesn't notify the plugin.
- Hiding the window through focus loss, IPC or reload ends prompt mode without a submit. The host clears the query, as on every hide.
- The host overwrites its own input buffers after `submit` returns or when prompt mode ends without a submit. The toolkit's text input can contain internal copies for longer. The host can't prevent this.

## 8. Configuration

### 8.1 Location and format

The configuration file is `$XDG_CONFIG_HOME/keyboard-launcher/config.yaml`, with `~/.config/...` as the fallback. The format is YAML. Unknown keys are errors.

- A missing file is a configuration error.
- Duplicate keys within one mapping are errors. The host resolves anchors, aliases and merge keys before validation.
- Every string value must be valid UTF-8 without NUL bytes.
- A null value counts as absent for lists, mappings and settings, and is an error for every other type. A quoted `""` is an empty string and distinct from null.

### 8.2 Schema

| Key | Type | Default | Meaning |
|---|---|---|---|
| `interface.backend` | `auto` or `xcb` | `xcb` on Linux and the BSDs, `auto` elsewhere | Display platform, read at startup only (section 4). |
| `window.width` | int px | 810 | Fixed window width. |
| `window.max_height` | int px | 640 | Maximum height before scrolling. The default fits a section header and three grid rows at the default width. |
| `window.top` | number in [0, 1] | 1/3 | Top edge position as a fraction of the screen's available height. |
| `window.hide_on_focus_loss` | bool | true | Hide the window when it loses focus (section 4). A reload applies a new value immediately. |
| `window.hide_on_focus_loss_delay_ms` | int ms, 0 or more | 0 | Time without focus before the window hides. 0 hides it immediately (section 4). |
| `language` | `auto` or language tag | `auto` | Language of the window text and of localized plugin data. `auto` uses the language of the desktop session ([`0003-i18n.md`](0003-i18n.md) section 2). |
| `mouse.pointer_events` | bool | true | Pointer input for items, the action menu and the result area. False limits it to the query input (section 7.4). |
| `mouse.middle_click_paste` | bool | false | A middle click pastes the primary selection into the query (section 7.4). |
| `limits.items_per_section` | int | 100 | Default item cap per section. |
| `clipboard.sensitive_clear_seconds` | int | 45 | Delay before the host clears a `sensitive` copy (section 6.3). |
| `clipboard.copy_hide_delay_ms` | int ms, 0 or more | 0 | Delay before the window hides after a `copy`. 0 disables the delay (section 6.3). |
| `plugin_paths` | list of paths | empty | Search directories for plugin libraries, in order. The host expands a leading `~`. |
| `instances` | list | empty | Ordered instance list. The order defines section priority. |
| `instances[].name` | string `[a-z0-9_-]+` | required | Unique instance identifier and private directory name. |
| `instances[].title` | string | `name` | Section header text. |
| `instances[].plugin` | string | required | Plugin library base name, or a value that a privileged plugin claims ([`0006-privileged-plugins.md`](0006-privileged-plugins.md) section 2), such as `builtin` (section 9). |
| `instances[].max_items` | int | `limits.items_per_section` | Item cap for this instance's section. |
| `instances[].private_dir` | `temporary` or `persistent` | `temporary` | Kind of the instance's private directory (section 6.2). |
| `instances[].show_highlights` | bool | false | Show the highlights of the instance's items (section 7.3). |
| `instances[].triggers` | list | required | Each entry has `match` (`any`, `prefix`, `regex`) and `pattern` (required unless `any`). |
| `instances[].triggers[].completion` | string | none | Query that the `help` command shows for a `regex` trigger (section 9). |
| `instances[].settings` | mapping | empty | Opaque to the host. Values are strings or lists of strings. Nested mappings are errors. An instance of a privileged plugin accepts a tree instead (0006 section 3). |

- Every `int` is a decimal integer from 1 to 2147483647. A `number` consists of decimal digits with an optional fraction, such as `0.25`, without a sign or exponent. A `bool` is the plain scalar `true` or `false`.
- A `plugin_paths` entry must be absolute after `~` expansion.
- `instances` and each instance's `triggers` must be lists of mappings. `triggers` must have at least one entry.
- `name`, `title` and `plugin` are non-empty. Names are unique across instances.
- A `plugin` value must not contain `/`. If a privileged plugin claims a value, it must also accept it. `<root>.` with an empty rest is always an error (0006 section 2).
- `pattern` is a non-empty string for `prefix` and `regex`, and an error for `any`. An invalid regex is an error on the `pattern` line that includes the PCRE2 error offset. `\C` is invalid, since it could split a UTF-8 sequence in a capture.
- `completion` is a non-empty string on a `regex` trigger and an error on other triggers. The completion of a `prefix` trigger is its pattern, and an `any` trigger doesn't have one. The host doesn't check `completion` against the pattern. It can match a different trigger of the instance. Routing ignores it.

This configuration defines three instances:

```yaml
window:
  width: 810
  max_height: 640
  top: 0.25

plugin_paths:
  - "~/.local/lib/keyboard-launcher/plugins"

instances:
  - name: "games"
    title: "Games"
    plugin: "desktop-entries"
    triggers:
      - match: "regex"
        pattern: "\\.(.*)"
    settings:
      directories: ["~/Games/launchers"]

  - name: "videos"
    title: "Videos"
    plugin: "mpv"
    max_items: 500
    private_dir: "persistent"
    triggers:
      - match: "any"
    settings:
      root: "~/Videos"
      extensions: ["mkv", "mp4", "webm"]
      socket: "~/.cache/mpv-socket"

  - name: "builtin"
    title: "keyboard-launcher"
    plugin: "builtin"
    triggers:
      - match: "any"
    settings:
      commands:
        - command: "quit"
        - command: "reload"
```

### 8.3 Load and reload

- A configuration diagnostic has the form `<config file path>:<line>: <message>` with 1-based lines, or `<config file path>: <message>` if a line doesn't apply.
- Validation reports every error it detects. A YAML syntax error ends parsing and is the only diagnostic of that attempt.
- An invalid configuration at startup doesn't stop the host. The host runs without instances and shows the configuration errors as host diagnostics (section 7.6). IPC commands work, including `reload`.
- On `reload`, the host fully parses and validates the new configuration before it changes any state. If the configuration is invalid, the running instances don't change, the errors replace the host diagnostics, and the client receives the errors in an `error` response.
- A valid reload destroys all instances (section 10.7), unloads all libraries, then loads and creates the new set in configured order. A non-empty query then starts a new generation in the new set.
- For a `plugin` value that a privileged plugin claims, the host doesn't load a library (0006 section 2). Every other value is a base name: `foo` refers to the file `foo` plus the platform's shared library suffix. The host uses the first `plugin_paths` directory that contains the file. If that file fails to load, the host doesn't search later directories.
- The host disables an instance if its library is missing, fails to load, has a different ABI version or has an invalid descriptor (section 10.2), or if creation fails. The host diagnostic has the form `instance <name>: <reason>`. The reason for a failed creation is `create failed`. Other instances still load.
- `reload` reports these failures in its `error` response after the load is complete, including the result of every `create`. The host waits for these results without blocking its UI thread. It doesn't accept further IPC commands until it sends the response.

### 8.4 Example configuration

`keyboard-launcher --print-example-config` writes an example configuration as a starting point for the user's own file.

- The command doesn't take a lock, contact a host or open a display connection. It doesn't read the configuration file or the environment. It exits with `0`, or with `1` and a diagnostic on stderr when a write to stdout fails. A further argument is a usage error (exit `2`).
- The output is UTF-8 YAML that is valid under sections 8.1 and 8.2 without changes. It depends only on the build, so one binary always prints the same bytes.
- The output contains every top-level key with its default value. `window.top` is `0.33`, since one third doesn't have an exact decimal form.
- `plugin_paths` contains one absolute placeholder path with a comment that instructs the user to replace it. With the placeholder, every bundled instance fails to load as in section 8.3, and the built-in sources work.
- `instances` lists one instance per bundled plugin in the build, then the single `builtin` instance of [`0007-builtin.md`](0007-builtin.md) section 6. The output doesn't list plugins outside the build.
- Bundled instances have the order of the plugin table in [`0002-bundled-plugins.md`](0002-bundled-plugins.md) section 1, except that `calc` comes before every instance with an `any` trigger. Each one uses its plugin's example trigger and an example value for every required setting. Optional settings appear only if the user probably has to change the default.
- Comments explain only non-obvious values, such as a regex, a placeholder or a unit. Each comment has at most two lines. Comments are in the source language, since the output is a file for the user to edit.

## 9. Built-in sources

The `builtin` source provides the commands `help`, `quit` and `reload`. [`0007-builtin.md`](0007-builtin.md) specifies it.

## 10. Plugin ABI

### 10.1 General rules

- The interface is plain C. C++ types, Qt types, exceptions and RTTI don't cross the boundary.
- A string is a UTF-8 pointer plus a byte length. An empty string means that the field is absent, except for captures, which have a separate set state (section 7.1).
- Every string from the host to a plugin has a non-null pointer and a NUL byte at position length. The length doesn't include the NUL. Plugins can therefore pass paths, settings and captures directly to C interfaces. The host reads strings from a plugin by length only, and they don't require a terminator.
- Only the side that allocated memory frees it. Data from host to plugin is valid for the duration of the call. The host copies data from a plugin before the call returns.
- Versioning is strict. The library exports a single ABI version number, and the host loads only libraries with a version equal to its own. Any ABI change increments the version.

### 10.2 Entry point

The library exports exactly one well-known symbol. It returns a static descriptor with:

- The ABI version.
- The plugin identifier, the human-readable name and a one-line description.
- The function table for `create`, `destroy`, `query`, `invoke`, `visible` and `submit`. The `visible` entry can be null if the plugin doesn't use visibility hints. The `submit` entry can be null if the plugin doesn't use `prompt` actions.

The host reads the ABI version before any other field, since the remaining layout depends on the version. A descriptor is invalid if another entry is null, or if a string exceeds the length limit (section 10.8) or is not valid UTF-8.

### 10.3 Host services

The host passes a service table to `create`, plus an opaque instance token that is valid until `destroy` returns. The services are:

| Service | Callable from | Meaning |
|---|---|---|
| read setting | any thread | Look up a settings key as a string or a list of strings. |
| setting count | any thread | Number of values of a settings key: 1 for a string, 0 for an empty list. Reports an absent or null key as absent, distinct from an empty list. |
| item cap | any thread | Effective item cap of the instance's section. A plugin can use it to stop a search early. |
| private directory | any thread | Path of the instance's writable directory (section 6.2). |
| config directory | any thread | Directory of the configuration file, for resolving relative paths in settings. |
| expand path | any thread | Expand a leading `~` in a path into a plugin buffer. |
| follow up | worker, during `invoke` | Set the follow-up action (section 10.6). A later call replaces an earlier one. |
| log | any thread | Write a diagnostic line with the instance name to stderr. The host escapes control bytes as `\xNN`, so each message is one line. |
| is canceled | any thread | True once a newer generation supersedes the specified one. |
| wait | any thread | Block for a specified duration. Returns true after the full duration, or false as soon as the generation is canceled, including before the call. Plugins can use it to debounce or retry without polling. |
| set layout | any thread | Set the section layout for a generation. |
| push items | any thread | Append a batch of items to a generation's section. |
| set image | any thread | Replace the image of an item identified by (generation, key). |
| diagnostic | any thread | Report a plugin diagnostic for a generation (section 7.6). The host discards empty messages, messages with invalid UTF-8 and calls beyond the limit. |
| parse YAML | any thread | Parse a YAML source buffer or file into a read-only document (section 10.9). |
| read YAML | any thread | Read a document's nodes (section 10.9). |
| free YAML | any thread | Release a document (section 10.9). |
| translate | any thread | Translate a message with plural selection and placeholders into a plugin buffer ([`0003-i18n.md`](0003-i18n.md) sections 3 and 4). |
| filter match | any thread | Return whether a filter text matches a list of fields. |
| filter rank | any thread | Return whether a filter text matches a list of fields, and the match quality. |
| language | any thread | Preferred language tag at an index, in order, or the end of the list ([`0003-i18n.md`](0003-i18n.md) sections 2 and 4). |

- Every generation-scoped service has the instance token and a generation number as parameters.
- The host accepts and discards calls for superseded generations. Plugins don't have to synchronize with the host to prevent stale updates.
- The host drops and logs a pushed item that violates section 6. The rest of its batch remains. These are violations:
  - a missing key or title
  - a key that the plugin already pushed in that generation
  - a non-empty image with an unknown kind
  - a `file` image that is not an absolute path
  - a `buffer` image with a width, height or payload length that violates section 6.2
  - an `svg` or `text` image above its length limit
  - an image payload beyond the generation's image payload quota
  - an action without a label
  - an unknown action kind
  - `spawn` without argv or with an empty program
  - `prompt` without exactly two non-empty payloads, or from a plugin without `submit`
  - any other kind without exactly one non-empty payload
  - invalid UTF-8
  - a value beyond a limit of section 10.8
- The host ignores the `sensitive` flag on kinds other than `copy`, and `cwd` on kinds other than `spawn`. It ignores unknown flag bits on items and actions.
- The host discards `set image` for a key that isn't in the generation's section, such as a key beyond the item cap. It discards and logs `set image` with an image that would make the item a violation.
- If the image payload is empty, the host ignores the image kind and shows the fallback image. It ignores width and height on kinds other than `buffer`.
- `buffer` and `svg` payloads count toward the image payload quota of their (instance, generation) when the host accepts them from a pushed item or a `set image`. Replacing or dropping an image doesn't return its bytes to the quota. An item or `set image` with a payload that would exceed the quota is a violation. The host still accepts later, smaller payloads that fit.
- `expand path` replaces a `~` that is the whole path or precedes `/` with the home directory of section 3.2. It returns every other path unchanged, including `~user` forms and relative paths. The output follows the buffer contract of the translate service ([`0003-i18n.md`](0003-i18n.md) section 4): UTF-8 plus a NUL. The host writes it only if the buffer is large enough for both, and always returns the length without the NUL. For invalid UTF-8 or a result above the string length limit (section 10.8), the host returns an empty result and 0, and logs the error.
- `filter match` splits the filter into terms on characters with the Unicode `White_Space` property. It matches when every term occurs as a substring of at least one field. The comparison uses Unicode simple case folding (`CaseFolding.txt` statuses C and S). It is independent of locale and doesn't normalize, so precomposed and decomposed forms are different. Bytes outside valid UTF-8 aren't folded and compare exactly.
- `filter match` reads strings by length. A null string counts as empty, and a null field list counts as an empty list. A filter without terms matches everything, including an empty field list. A filter with terms doesn't match an empty field list. A plugin can therefore use an empty field list to detect whether a filter has terms.
- `filter rank` matches under the same conditions as `filter match`. For a match, it also returns two counts: the terms with a whole word as their best occurrence, and the terms with a word prefix as their best occurrence.
- Each term counts in exactly one tier, based on its best occurrence across all fields. The order from best to worst is whole word, word prefix, substring.
- A word boundary is the edge of a field, a `White_Space` character, a character of the Unicode general category P (punctuation) or an ASCII punctuation character. The host evaluates boundaries on the folded text. The ASCII set adds the symbols of Unicode category S, such as `$`, `+` and `|`. Every other character, and every byte outside valid UTF-8, is a word character.
- A whole-word occurrence has a boundary on both sides. A word-prefix occurrence has a boundary only before it.
- A filter without terms matches with both counts at 0.
- A generation is current for an instance until the next query that routes to that instance or a query that no longer selects it.

### 10.4 Threading and lifecycle of a query

- Each instance has one dedicated worker thread. All calls into an instance (`create`, `query`, `visible`, `invoke`, `submit`, `destroy`) run serially on that thread in enqueue order. Plugin state that only these calls access doesn't require locks.
- `create` is the first call. If it fails, the host doesn't make further calls into the instance, including `destroy`. The plugin releases its partial state before it returns.
- A new generation that selects an instance cancels the instance's previous generation and enqueues a `query` call. It replaces a queued `query` call that hasn't started, and discards queued `visible` calls of older generations.
- `query` receives the generation number and the match context, pushes items through host services and returns. After it returns, the host discards further `push items` calls for that generation.
- `set image`, `set layout` and `diagnostic` stay valid after `query` returns, until a newer generation supersedes the current one. A plugin's background threads can therefore send thumbnails later.
- The host combines incoming pushes and image updates into display updates. It preserves the arrival order within a section.

### 10.5 Visibility hints

- Whenever the set of displayed items of an instance's section changes (scrolling, window resize, new items), the host enqueues `visible(generation, keys)`. The keys are the complete current set in display order and include a host-defined margin beyond the viewport.
- The queue contains at most one `visible` call per instance. A newer set replaces a queued one.
- A `visible` call can't run while `query` is running for that instance. Plugins that require early hints return from `query` quickly and do slow work, such as thumbnail generation, on their own threads.
- Hints are advisory. The plugin can prioritize, defer or skip image work for keys outside the set. Correctness must not depend on hints.

### 10.6 Invoke

- Activating an `invoke` action cancels the instance's current generation and enqueues `invoke(action id, item key)` on the instance's worker.
- `invoke` returns a disposition: "hide", "keep shown" or "keep results". Any other value means "hide".
- For "keep shown", the host re-runs the current query as a new generation.
- For "keep results", the canceled generation becomes current again, unless another generation started in the meantime. Its section, selection and view don't change. Item pushes remain closed. The host accepts images and plugin diagnostics again. Images and diagnostics sent during the cancellation are lost, except as specified in the next item. The host then repeats the section's last visibility hint, so the plugin can send images again.
- During `invoke`, the host buffers plugin diagnostics for the canceled generation, which is the generation of the plugin's latest `query`. For "keep results", they appear after the generation's earlier diagnostics, within the same limit. For any other disposition, or for a `set_query` follow-up, the host discards them. A failed `invoke` can therefore report the error without re-running the query.
- During `invoke`, the plugin can set one follow-up action through a host service. All kinds except `invoke` and `prompt` are valid. The host copies the action during that call (section 10.1). After `invoke` returns, the host runs the follow-up like an action that the user activates, except that the disposition controls the window after a `spawn`, `open` or `copy` follow-up. A `set_query` follow-up starts its own generation, and the host ignores the disposition. Plugins can use follow-ups for payloads that they fetch only on activation, such as a secret, and for starting a process while the results stay visible.
- Submitting a prompt (section 7.7) cancels the instance's current generation and enqueues `submit(action id, item key, input)` on the instance's worker. The rules above for dispositions, buffered diagnostics and the follow-up also apply to `submit`.
- The input is UTF-8 text and valid until `submit` returns. The plugin must not store a reference to it, and must overwrite any copy when it no longer requires it.
- Plugins must not start processes or access the clipboard on behalf of the host. They use declarative actions for these effects.

### 10.7 Destroy

- The host discards queued `query` and `visible` calls, enqueues `destroy`, cancels the current generation and waits for the worker thread to finish. Queued `invoke` and `submit` calls still run before `destroy`.
- Before `destroy` returns, the plugin must stop and join every thread it started. After `destroy` returns, the instance token is invalid and the host removes a temporary private directory (section 6.2).

### 10.8 Trust and failure

- Plugins are trusted code in the host's address space. A crash or deadlock in a plugin is a crash or hang of the host. In return, plugin calls don't have IPC overhead and only a single ABI contract exists.
- Plugin-supplied lengths and counts can't corrupt host memory. The host checks each one against the limits below before it allocates or computes a size, uses overflow-checked size arithmetic, and validates its own copy without rereading plugin memory. The host drops a violating item (section 10.3). It discards and logs any other violating call.
- A length or count within the limits that exceeds the plugin's actual buffer still causes the host to read beyond the buffer. This is a plugin defect under this trust model. It can crash the host but can't cause writes outside host-owned memory.
- The host reads a batch up to the remaining item cap of the section (section 7.2). It doesn't access entries beyond the cap.

| Limit | Value |
|---|---|
| String length | 65536 bytes |
| Actions per item | 32 |
| Arguments per action | 4096 |
| Diagnostics per (instance, generation) | 4 |
| `text` image length | 64 bytes |
| `buffer` image width and height | 1024 pixels each |
| `svg` image length | 1 MiB |
| Image payload quota per (instance, generation), `buffer` and `svg` | 64 MiB |
| YAML source size | 16 MiB |

- The host doesn't block its UI thread on plugin calls, with one exception: `destroy` during reload and quit.

### 10.9 YAML documents

The host parses YAML for plugins. Plugin-owned files therefore follow the same rules as the configuration, and plugins don't have to include a parser.

- The source is either a buffer or a file path. A relative path resolves against the config directory. A missing or unreadable file, or a source above the size limit, is an error without a line.
- The parsing rules of section 8.1 apply, except the rule for unknown keys, since only the plugin can evaluate them. Duplicate keys within one mapping are errors. The host resolves anchors, aliases and merge keys. Every scalar must be valid UTF-8 without NUL bytes. A null value is distinct from a quoted `""`.
- A failed parse returns one error instead of a document. The error has a message, and a 1-based line if one applies. A syntax error ends parsing, as in section 8.3. The plugin formats its own diagnostic from both, such as `<file>:<line>: <message>`.
- A document is a read-only tree. Each node is a mapping, a sequence, a scalar or a null, and has its 1-based source line. The line of a mapping entry is the line of its key. A value without source text, such as an empty list entry, has its parent's line. Mapping entries are in document order and provide their key. Sequence entries are in document order.
- Strings from a document stay valid until the plugin frees the document. A document is independent of generations, and any thread can read it.
- The plugin frees every document it parsed. The host frees all remaining documents when `destroy` returns.

## 11. Illustrative plugin behaviors (non-normative)

### 11.1 Video files

The bundled `mpv` plugin ([`0002-bundled-plugins.md`](0002-bundled-plugins.md) section 3) implements this pattern.

- The instance triggers on `any` and matches the query against relative paths under its configured root.
- It sets layout `grid` and immediately pushes items with a generic video icon.
- The instance has a persistent private directory. A plugin-owned thread pool generates thumbnails there and sends them through `set image`. The plugin reuses thumbnails after a restart if they are still valid for the source file. The pool processes the latest visibility set first and doesn't process keys that weren't visible.
- The default action plays the video. Further actions include `open` for the containing directory.

### 11.2 Desktop entries from fixed directories

The bundled `desktop-entries` plugin ([`0002-bundled-plugins.md`](0002-bundled-plugins.md) section 10) implements this pattern.

- The instance triggers on regex `\.(.*)`. The query `.` lists all entries. `.ste` filters the entries' names by capture 1.
- It reads `*.desktop` files only from its configured directories. It doesn't read XDG paths.
- The default action is `spawn` with argv from `Exec=`, after unquoting and field-code expansion per the Desktop Entry Specification. Desktop actions are further `spawn` actions.

## 12. Rejected alternatives

- Global shortcuts are unreliable under Wayland, including through XWayland.
- Native Wayland (including layer-shell) doesn't guarantee focus and placement on all compositors.
- Out-of-process plugins over pipes add serialization cost per keystroke and require a second contract.
- Broadcasting every query to every plugin costs one call per plugin per keystroke, and the user can't see the routing.
- Host-side frecency makes the order non-deterministic and independent of the configuration.
- Size-prefixed, append-only ABI structs aren't necessary at present. The plugin set is small and recompiling is cheap.
- Passing the home directory to plugins instead of an `expand path` service would duplicate the `~` rules in every plugin.
- A filter helper header for bundled plugins would duplicate the filter rule in out-of-tree plugins, since they get only the ABI header.
- Encoded raster payloads such as PNG or JPEG, and further pixel formats, would add more in-memory raster forms. A plugin decodes to `RGBA8` itself or writes a file to its private directory.
- A compiler can't check a width and height header inside the `buffer` payload.
- A row stride for `buffer` would require more than one length rule.
- Returning replaced or dropped payload bytes to the quota would require the host to track all references to each copy. The generation's lifetime already limits the counter.
- A scheme prefix such as `text:` inside the image string is ambiguous, since icon theme names can contain `:`.
- A separate glyph field next to the image would result in two fields for one slot, and `set image` couldn't switch between them.
- Cropping grid images to the thumbnail's aspect ratio removes most of the content of logos and banners.
- An item flag for a pending image isn't verifiable by the host. A plugin's own pending image has the same purpose.
- Host-scheduled debouncing of `query` calls requires main-thread timers and rules for the content of a delayed section.
- Diagnostics as items without actions would be selectable and count toward the item cap, and the host would elide them like subtitles.
- A YAML event stream for plugins would require every plugin to rebuild the nesting state of the tree.
- Syntax-only YAML checks would duplicate the duplicate key, UTF-8 and NUL checks in every plugin.
- A build-time or executable-relative `plugin_paths` value in the example configuration requires install rules, which don't exist yet.
- Plugins outside the build would fail to load if the example configuration listed them.
- Writing the example configuration into the config directory requires a policy for overwriting an existing file. With a redirect, the user decides this.
- An instance-level help completion key could conflict with the instance's own `prefix` triggers.
- Secret input in the query would be visible in plain text, and the host would route it to every matching trigger.
- Masking the query instead of a separate prompt mode would still route the masked text to the `query` calls of other instances.
- Prompt input as an extra `invoke` argument changes a function that every plugin implements. A nullable `submit` affects only plugins with prompts.
- Help completions as a setting of the `help` instance would be in a different place than their trigger. Renaming an instance would invalidate them without an error.
- A fatal exit on an invalid startup configuration would report the error only on stderr. If a compositor starts the host, stderr is rarely visible.
- A debounce delay in the plugin descriptor would delay every trigger of an instance, including triggers with immediate results.
- An action menu inside the result area doesn't fit below its item in a window with one or two rows.
- Increasing the window height while the action menu is open would change the frame on every Alt tap.
- A hover tooltip for elided text wouldn't work for keyboard users. Hover already selects the item, so the full text of the selection covers both cases.
- A footer block with permanently reserved space would show an empty strip.
- A full-text popup below the selected item after a 400 ms delay covered the next row or grid row.
- A footer block that shrinks the result view below the height cap moved the rows by its height whenever the selection changed between elided and unelided items.
- A footer block over the bottom of the result area covered rows, including the selected item's own texts.
- Footer completions for list items would duplicate the completion on the row.
- Grid completions in the full-text block would show and hide the block on every selection change and resize the window.
- "complete to" before a grid completion in the footer uses width that the completion requires.
- Expanding the selected cell in place doesn't work in the last visible row, since the result area clips it.
- Scrolling elided text as a marquee is an animation and slow to read.
- A draggable scroll thumb with a clickable track conflicts with the rule that pointer dragging doesn't scroll. The wheel and keyboard already provide access to every row.
- A scroll indicator that hides after a pause in scrolling wouldn't show that more results exist while the window is idle.
- A click that closes the action menu and also acts on the item below it would behave differently between platforms, since Wayland compositors can discard the click that dismisses a grabbing popup.
