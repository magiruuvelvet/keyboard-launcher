# keyboard-launcher: initial specification

Revision 58, 2026-12-20. Implementation part: [`0001-initial-impl.md`](0001-initial-impl.md). UI mockup: [`0001-initial-mockup.html`](0001-initial-mockup.html).

Until a v1 release is formalized, the plugin ABI may change incompatibly and its version stays 1. The increment rule of section 10.1 applies from v1 on.

## 1. Scope

keyboard-launcher is a resident, keyboard-driven launcher for Linux desktops. A single long-lived host process owns the window, the configuration and all loaded plugins. A short-lived client invocation of the same executable controls the host over IPC. Window managers and compositors bind that client command to keys instead of relying on global shortcuts.

The host does nothing domain-specific by itself. Every result shown is produced by a plugin instance selected by declared trigger rules, except a small set of built-in sources (section 9).

## 2. Terminology

| Term | Meaning |
|---|---|
| host | The resident process owning window, config, plugins. |
| client | A transient invocation sending one IPC command to the host. |
| plugin | A shared library implementing the plugin ABI (section 10). |
| instance | One configured, named activation of a plugin. One plugin may back many instances. |
| trigger | A match rule attached to an instance. |
| query | The current input text. |
| generation | A monotonically increasing counter, incremented on every query change and on every re-run of the unchanged query. |
| section | The ordered set of items one instance produced for one generation. |
| item | One selectable result. |
| action | One operation an item can perform when activated. |

## 3. Process model

### 3.1 Invocation

| Command line | Role | Behavior |
|---|---|---|
| `keyboard-launcher` | host | Acquire singleton lock, start resident. Fail with exit 1 if the lock is held. |
| `keyboard-launcher toggle` | client | Show if hidden, hide if shown. |
| `keyboard-launcher show` | client | Show window, clear query, focus input. No-op if shown. |
| `keyboard-launcher hide` | client | Hide window and clear query. No-op if hidden. |
| `keyboard-launcher reload` | client | Reload configuration and all instances (section 8.3). |
| `keyboard-launcher quit` | client | Terminate host cleanly. |
| `keyboard-launcher --print-example-config` | none | Write an example configuration to stdout (section 8.4). |

Client exit codes are `0` for success, `1` when no host is running, `2` for usage errors and `3` when the host reported an error or the exchange failed after connecting, the diagnostics go to stderr, one per line. No socket file, or one without a listener, means no host is running.

`SIGINT` and `SIGTERM` terminate a running host cleanly, like `quit`, with exit code `0`. Once teardown has started, a further signal takes the action the host was started with, which ends a teardown stuck in a plugin's `destroy`. A signal ignored at host start stays ignored.

### 3.2 Singleton lock

- The runtime directory is `$XDG_RUNTIME_DIR/keyboard-launcher/`, falling back to `/tmp/keyboard-launcher-<uid>/`. It is created with mode `0700` and checked like the temporary root (section 6.2).
- Relative values of `XDG_RUNTIME_DIR`, `XDG_CONFIG_HOME`, `XDG_CACHE_HOME` and `TMPDIR` count as unset. `~` stands for `$HOME`, falling back to the user database entry. The host exits non-zero if neither yields an absolute path.
- The host takes an exclusive advisory lock (`flock`) on `lock` inside the runtime directory and holds it for its lifetime. The kernel releases it on any exit, including crashes. A stale lock is therefore impossible.
- Only after acquiring the lock does the host remove any leftover `socket` file and bind a new one. A socket file without a held lock is always stale.

### 3.3 IPC protocol

- The transport is a Unix stream socket at `<runtime dir>/socket` with mode `0600`.
- The host rejects connections whose peer uid (`SO_PEERCRED`) differs from its own.
- Each connection carries exactly one request and one response, then closes.
- A request is one line: a command word from section 3.1, terminated by `\n`. Encoding is UTF-8. Maximum length 4096 bytes including the `\n`.
- The host closes the connection without a response when the request line is not complete within 500 ms, is too long, is not UTF-8, or is followed by further bytes.
- A response is either `ok\n`, or `error <count>\n` followed by `<count>` diagnostic lines, each terminated by `\n`. `<count>` is a decimal number of at least 1. Control bytes inside a diagnostic are escaped as `\xNN`, which keeps each diagnostic on one line.
- Unknown commands yield `error 1` with the diagnostic `unknown command`.
- The host processes commands in arrival order on its main thread.
- `quit` is answered `ok` before teardown starts. A command still unanswered when the host shuts down gets `error 1` with `host is shutting down`. The client waits for the response without a timeout, since `reload` waits for every instance's `destroy`.

## 4. Display platform

- `interface.backend` (section 8.2) selects the display platform: `xcb` runs the host as an X11 client, connecting through XWayland in a Wayland session, and `auto` leaves the choice to the UI toolkit. X11 permits the host to place, raise and focus its own window on demand, which Wayland forbids to ordinary clients, and `xcb` is therefore the default on Linux and the BSDs.
- The backend is read once at startup. A reload doesn't change it, and a new value takes effect when the host restarts.
- An invalid configuration at startup still selects the backend its `interface.backend` key states, unless that key is itself invalid or the file has a YAML syntax error. Its errors then show in a window on the backend the user chose (section 8.3).
- The window is undecorated, stays above other windows and is excluded from taskbars and pagers.
- On show, the window is centered horizontally on the screen containing the pointer and takes keyboard focus. Its top edge sits at the configured fraction of that screen's available height (`window.top`, section 8.2), and it stays there while the height follows the content.
- The window hides on focus loss, unless `window.hide_on_focus_loss` (section 8.2) is false. With a non-zero `window.hide_on_focus_loss_delay_ms`, it hides only once it has stayed unfocused for that many milliseconds, and regaining focus meanwhile keeps it shown.
- The window has a fixed width. Its height follows the content up to a configured maximum, beyond which the result area scrolls.
- While the result area's content is taller than the area, a scroll indicator sits at its right edge. Its length relative to its track is the visible fraction of the content, never below a minimum length, and its position follows the scroll offset, touching the track's top and bottom at the first and last scroll position. It takes no pointer input.
- All text uses the font family that the system font configuration picks as the default. The font families in the mockup are only placeholders.
- No cosmetic animation exists anywhere: no fades, slides, smooth scrolling or animated transitions. State changes render in the next frame.

## 5. Child processes

All processes started by the host (actions of kind `spawn` and `open`, section 6.3) obey these rules.

- The child is fully detached: new session, not a child of the host after startup (double fork or equivalent), stdin/stdout/stderr bound to `/dev/null`, no inherited file descriptors besides those three.
- The working directory is the action's `cwd` if given, else `$HOME`. A `cwd` that is not an absolute path to a directory is a failure to start.
- A program name containing `/` is a path, resolved against the working directory when relative. Any other name is searched in the `PATH` of the child's environment, or the system default search path without one. Relative `PATH` elements, including empty ones, are skipped.
- The environment is the one the host was started with. Variables the host changes on itself to force its display platform are restored to their original value, or removed if they were originally unset. In a Wayland session, launched applications therefore pick their native backend unless the user's environment says otherwise.
- The host does not wait for, track or reap the launched program beyond what detaching requires.
- Failure to start is logged. It is not reported to the plugin.

## 6. Data model

### 6.1 Item

| Field | Required | Meaning |
|---|---|---|
| key | yes | Opaque string, unique within (instance, generation). Identity for selection and image updates. |
| title | yes | Primary text. |
| subtitle | no | Secondary text. |
| image | no | Image reference (section 6.2). |
| highlight | no | Boolean, false when absent. Marks the item as standing out from its section. Shown only where the configuration allows it (section 7.3). |
| completion | no | Query text applied by Tab (section 7.4). |
| actions | no | Ordered list of actions. The first is the default. An item without actions is not activatable. |

Strings are UTF-8.

### 6.2 Image reference

An image reference carries an explicit kind and a payload, plus a width and a height that only `buffer` uses. The kinds are:

- `file`, an absolute file path to an image file the host can decode,
- `buffer`, pixels in memory, `RGBA8` with straight alpha: four bytes per pixel in the order red, green, blue, alpha, rows top to bottom without padding. Width and height are each between 1 and the side limit of section 10.8, and the payload is exactly width × height × 4 bytes,
- `svg`, an SVG document as raw XML. The host passes it to its toolkit unchecked, and a document the toolkit can't render shows the fallback,
- `icon`, a freedesktop icon theme name,
- `text`, a short UTF-8 text (limit in section 10.8), typically one grapheme cluster, which the host draws as a glyph.

The host decodes, scales and caches images. `buffer` and `svg` payloads are bytes, not strings. They are exempt from the UTF-8 rule and the string length limit, and have their own limits in section 10.8.

- A `text` image is drawn as one line in the theme's text color with the window font and the platform's font fallback, centered in its slot, its line height fitted to the slot's height and shrunk further if its width would not fit. The host does not check whether any installed font covers the text.

- An item without an image, with an image that cannot be resolved or decoded, or with an image still being decoded shows the host's fallback image. The fallback is the same generic outlined glyph in a dim theme color for every plugin, drawn on the row or cell background without a filled area.
- The host does not distinguish a pending image from an absent one. A plugin that delivers images late pushes its own pending image first, typically an icon theme name, and replaces it with `set image`. A plugin without per-item images may push one plugin-wide image, such as a logo, on every item.
- Images keep their aspect ratio and are shown whole, centered in their slot, the rest of the slot stays blank. A `file`, `buffer` or `svg` image in a grid cell may take the whole thumbnail area, every other image the icon size of its layout. A raster file image or a `buffer` image is never scaled above its own size, a vector file, `svg` or text image scales freely.

Each instance receives from the host a private, writable directory for derived files such as thumbnails. Its kind is chosen per instance in the configuration (`private_dir`), not by the plugin.

| Kind | Location | Lifetime |
|---|---|---|
| `temporary` (default) | `${TMPDIR:-/tmp}/keyboard-launcher-<uid>/instances/<name>/` | Created empty before `create`, removed recursively after `destroy` returns. A reload therefore starts every temporary directory empty. |
| `persistent` | `${XDG_CACHE_HOME:-~/.cache}/keyboard-launcher/<name>/` | Created if missing, never removed by the host. Survives reloads and restarts. |

- `<name>` is the instance name. The directory is exclusive to that instance for its lifetime.
- The instance owns the contents. The host only guarantees that the directory exists when `create` is called.
- At startup, after acquiring the singleton lock, the host removes the whole `instances/` subtree of the temporary root. This clears leftovers from a crashed host.
- The temporary root is created with mode `0700`. The host refuses to use it if it is a symlink, not owned by the host's uid, or grants any group or other permission, since `/tmp` is shared.
- The host deletes only inside the temporary root, never the root itself. A removal follows no symlink and stays on the filesystem it starts on.
- A persistent directory is a cache: the user may delete it at any time, and plugins must regenerate missing contents. Renaming or removing an instance orphans its persistent directory. The host does not track or clean those.

### 6.3 Action

Every action has a `label` and a `kind`. Kinds:

| Kind | Payload | Effect | Window after |
|---|---|---|---|
| `spawn` | `argv` (non-empty), optional `cwd` | Start detached process per section 5. No shell is involved. | hidden |
| `open` | path or URL | Hand to the desktop's default handler, started per section 5. | hidden |
| `copy` | text, optional `sensitive` flag | Place text on the CLIPBOARD selection as `text/plain;charset=utf-8`. | hidden |
| `set_query` | text | Replace query with text, cursor at end. | shown |
| `invoke` | opaque action id | Call back into the owning instance (section 10.6). | per plugin's return value |
| `prompt` | opaque action id, prompt text | Enter prompt mode (section 7.7), then pass the entered text to the owning instance (section 10.6). | per plugin's return value |

- The default handler is platform-specific. On Linux and the BSDs it is `xdg-open` with the path or URL as its only argument.
- When the window hides after an action, the query is cleared.
- The host remains the clipboard owner after a `copy`, as X11 clipboard semantics require. Content is lost when the host exits, unless a clipboard manager has taken it over.
- A `sensitive` copy also offers the target `x-kde-passwordManagerHint` with content `secret`, which tells clipboard managers not to record it. After `clipboard.sensitive_clear_seconds` the host gives up the selection, provided it still owns it with that content. The host overwrites its copy of the text in memory once it no longer owns the selection.
- With a non-zero `clipboard.copy_hide_delay_ms`, the window stays mapped for that many milliseconds after a `copy` before it hides, ignoring key and click input meanwhile. The query is cleared at once, as on every hide.

## 7. Query routing and result presentation

### 7.1 Triggers

An instance has one or more triggers, evaluated in declared order. The first matching trigger selects the instance for the current query.

| Match type | Matches when | Captures |
|---|---|---|
| `any` | Query is non-empty. | 0 is the full query. |
| `prefix` | Query starts with the pattern (byte-exact). | 0 is the full query, 1 is the remainder after the prefix. |
| `regex` | The pattern, in PCRE2 syntax, matches the full query (anchored at both ends). | 0 is the full query, 1..n are the groups. |

- An empty query selects no instance and shows no results.
- A regex whose matching fails, for example on a PCRE2 resource limit, does not match.
- The match context passed to the plugin consists of the query, the matching trigger's index and its captures.
- Each capture is either set or unset. A regex group that did not take part in the match is unset, which keeps it apart from a group that matched the empty string. Capture 0 and the prefix remainder are always set.
- A selected instance may return nothing. Zero items are a normal outcome and render no section.

### 7.2 Order

- Section order equals instance order in the configuration and nothing else. The host keeps no usage history and never reorders on its own.
- Item order within a section equals the order in which the instance pushed the items.
- The host enforces an item cap per section: the instance's `max_items` if set, otherwise `limits.items_per_section`. Pushed items beyond the cap are discarded. The cap bounds per-keystroke cost when a broad trigger matches thousands of candidates. Scrolling (section 4) is independent of the cap.

### 7.3 Sections and layout

- Each non-empty section renders a header with the instance title, followed by its diagnostics (section 7.6) and its items. A section with diagnostics counts as non-empty.
- A new generation clears the section of every instance at once, whether it selects the instance or not. A selected instance's section refills as the new generation's results arrive.
- A section has a layout, either `list` or `grid`, chosen by the plugin per query. The default is `list`.
- `list` renders one row per item with image, title and subtitle.
- `grid` renders fixed-size cells with a large image and the title beneath. Subtitle is optional, as a single line.
- An item's highlight shows only when its instance has `show_highlights` enabled (section 8.2). Otherwise the host ignores it. The plugin is not told either way.
- A highlighted list row has a bar in the theme's accent color filling the space between the window's left edge and the row, with no gap to the row's selection background. A highlighted grid cell has a border in the accent color around the whole cell. Both stay visible on a selected item, whose selection background they don't replace, and dim with their item while the action menu is open.
- A highlight changes nothing but the look. Order, selection, navigation, the item cap and the footer treat a highlighted item like any other.

### 7.4 Keyboard and pointer input

| Key | Context | Effect |
|---|---|---|
| text input | any | Edit query. Starts a new generation. |
| Up / Down | list section | Previous / next row. Crossing a section boundary enters the adjacent section at its nearest item: its last item going up, its first going down. |
| Up / Down | grid section | Same column in previous / next grid row, or the last cell of a shorter last row. Past the first / last grid row, behave as in list sections. |
| Left / Right | selection in grid section with more than one item | Previous / next cell, wrapping across grid rows within the section and stopping at its first and last cell. |
| Left / Right | otherwise | Move text cursor. |
| Page Up / Page Down | any | First item of previous / next section. |
| Enter | item selected | Run the item's default action. |
| Tab | item selected | If the item has a `completion`, apply it as `set_query`, otherwise nothing. A completion equal to the query re-runs it as a new generation. |
| Alt (tap), Menu | item selected | Toggle the action menu. |
| Ctrl+U | any | Clear the entire query regardless of cursor position. Starts a new generation and closes the action menu. |
| Esc | action menu open | Close the action menu. |
| Esc | otherwise | Hide window. |

- Prompt mode (section 7.7) replaces this table with its own keys.
- Navigation past the first or last item overall leaves the selection where it is, and navigation scrolls the selected item into view.
- An Alt tap is a press and release of Alt with no other key press in between. Alt used as a modifier for another key is not a tap.
- The action menu opens for a selected item with at least one action. It lists all actions of the item in order, each with its label and kind, and highlights the first one. Up and Down move within the menu, Enter runs the highlighted action, and Esc, an Alt tap or the Menu key closes it. Any other key, text input included, closes the menu and then takes its usual effect.
- The action menu also closes when the selection moves to another item, when its item scrolls out of view, when the window hides and on a pointer press outside the menu. A press outside the menu has no other effect.
- The action menu is a popup window, anchored to the selected item. It overlays the launcher window without moving any item and may extend past the window's frame. Opened by key, it sits in a list section with its top edge on the item's bottom edge and its left edge on the item's text, and in a grid section beside the cell with top edges aligned, on the right side if it fits inside the window, otherwise on the left side. Opened by a right click, its top left corner sits at the pointer, and a menu that would extend past the right edge of the screen moves left until it fits. A menu that would extend past the bottom of the screen moves up until it fits. It follows its item when the result area scrolls or changes, keeping its offset to the item.
- While the action menu is open, every other item is dimmed and the footer lists Enter to run the action and Alt, Menu or Esc to close the menu.
- A left click on an item selects it and runs its default action. A right click on an item selects it and opens its action menu at the pointer if it has at least one action.
- While the action menu is closed, moving the pointer over an item with no button held selects it, like keyboard navigation. Scrolling or changing results under a resting pointer does not.
- In the action menu, the pointer highlights the entry it hovers, and a left click on an entry runs that action.
- A middle click anywhere in the window inserts the primary selection at the query's text cursor if `mouse.middle_click_paste` is enabled (section 8.2), and does nothing otherwise, also inside the query input.
- Left presses and drags in the query input place the text cursor and select text, as usual. Other buttons, and any click on a section header or on empty space, do nothing.
- The wheel scrolls the result area. A wheel notch moves the result area at once by the desktop's configured lines per notch, a line being one list row. Devices that report a scroll distance move it by that distance. Pointer dragging does not scroll.
- Diagnostic rows (section 7.6) are never selected. Navigation skips them, and a click on one does nothing.
- With `mouse.pointer_events` disabled (section 8.2), the pointer has no effect beyond the query input and closing the action menu. Left presses and drags in the query input work as above, and a middle click whose press and release both land on it pastes under `mouse.middle_click_paste`. Hover, clicks on items and menu entries, and the wheel do nothing. A press outside the open action menu still closes it, with no other effect.
- While any row is shown and the action menu is closed, a footer lists the keys that apply, in this order: Enter with the label of the selected item's first action if it has actions, Tab if it has a completion, Alt and Menu if it has more than one action, and Esc always. Without rows there is no footer.
- A selected list item with a completion shows it next to the Tab key on its row, and the footer labels Tab "complete". A completion equal to the query shows "re-run" instead, as the query is already in the input.
- For a selected grid item, the footer shows the completion itself next to Tab, since cells have no room for it. It takes the width the other hints leave, eliding in the middle, but never less than the width of "complete". A completion equal to the query shows "re-run" instead, as the query is already in the input.
- While the selected item's title or subtitle is elided in its row or cell, the footer shows both whole in a block above the key legend, at once and without animation, also while the action menu is open. Otherwise the block is absent. It follows the selection and its item's text as results change. Pointer hover selects items, which makes the block serve pointer and keyboard alike.
- The block spans the window's width, with a line above it and another between it and the key legend. Title and subtitle wrap at word boundaries, or anywhere within a word longer than a line, and each shows at most 4 lines, the last one elided. Every line takes the line height of the window font at its size, whatever fallback fonts its glyphs come from. The block's height therefore depends only on its line counts.
- The block grows the window by its height and never covers a row. A window at `window.max_height` stays there, and the result area gives up the block's height instead, at most all of it, scrolling the selected item back into view when it changes.

### 7.5 Selection stability

- Selection is in automatic mode after each generation starts: the first item of the first non-empty section is selected, and the selection follows that position as sections arrive.
- Any explicit navigation switches to tracking mode: the selection sticks to the (instance, key) identity while sections above it appear or grow. If the tracked item disappears, the selection falls back to automatic mode.

### 7.6 Diagnostics

A diagnostic is one UTF-8 message rendered in its own row style. It has no actions, and its text wraps at the window width and is always shown in full.

- Host diagnostics are configuration errors and instance load failures (section 8.3). Each one is also logged.
- Host diagnostics render in a pinned section above all instance sections, for every query including the empty one. Its header reads `<count> problem` or `<count> problems`. Without host diagnostics the section is absent.
- Every load attempt replaces the host diagnostics. A valid configuration leaves the load failures of its instances. An invalid one leaves only its own configuration errors, while the running instances stay as they are.
- Plugin diagnostics belong to an (instance, generation) pair and are reported through a host service (section 10.3). They render at the top of the instance's section in report order, before its items, and disappear with the generation. They do not count against the item cap.

### 7.7 Prompt mode

Prompt mode takes one line of secret input for an instance, such as a passphrase, outside the query.

- Activating a `prompt` action enters prompt mode. The query and the current generation stay as they are, hidden behind the prompt.
- The input is cleared, shows typed text masked, and shows the action's prompt text as its placeholder. The result area shows only the owning section's header. The action menu and the footer's full-text block close.
- Text entered in prompt mode never becomes the query. It starts no generation, selects no instance and reaches no plugin except the owning instance through `submit` (section 10.6).
- The host neither blocks nor specially handles input methods in prompt mode.
- Editing keys, keyboard paste and Ctrl+U work on the input as on the query. A middle click pastes only under `mouse.middle_click_paste`. Navigation keys, Tab, an Alt tap and the Menu key do nothing.
- The footer lists Enter to submit and Esc to cancel.
- The input holds at most the string length limit (section 10.8). Further input is ignored.
- Enter leaves prompt mode, shows the hidden query and section again and submits the input, empty or not (section 10.6).
- Esc leaves prompt mode and shows the hidden query and section again, unchanged. Nothing reaches the plugin.
- Hiding the window, by focus loss, IPC or reload, leaves prompt mode without a submit. The query is cleared, as on every hide.
- The host overwrites its own buffers holding the input once `submit` returns or prompt mode ends without one. Copies the toolkit's text input keeps internally may outlive this, which the host can't prevent.

## 8. Configuration

### 8.1 Location and format

The configuration file is `$XDG_CONFIG_HOME/keyboard-launcher/config.yaml`, falling back to `~/.config/...`. The format is YAML. Unknown keys are errors.

- A missing file is a configuration error.
- Duplicate keys within one mapping are errors. Anchors, aliases and merge keys are resolved before validation.
- Every string value must be valid UTF-8 without NUL bytes.
- A null value counts as absent for lists, mappings and settings, and is an error for every other type. A quoted `""` is an empty string, not null.

### 8.2 Schema

| Key | Type | Default | Meaning |
|---|---|---|---|
| `interface.backend` | `auto` or `xcb` | `xcb` on Linux and the BSDs, `auto` elsewhere | Display platform, read at startup only (section 4). |
| `window.width` | int px | 810 | Fixed window width. |
| `window.max_height` | int px | 640 | Height cap before scrolling. The default fits a section header and three grid rows at the default width. |
| `window.top` | number in [0, 1] | 1/3 | Top edge position as a fraction of the screen's available height. |
| `window.hide_on_focus_loss` | bool | true | Hide the window when it loses focus (section 4). A reload applies a new value right away. |
| `window.hide_on_focus_loss_delay_ms` | int ms, 0 or more | 0 | How long the window may stay unfocused before focus loss hides it, 0 hides it right away (section 4). |
| `language` | `auto` or language tag | `auto` | Language of the window text and of localized plugin data. `auto` follows the desktop session ([`0003-i18n.md`](0003-i18n.md) section 2). |
| `mouse.pointer_events` | bool | true | The pointer acts on items, the action menu and the result area. False leaves only the query input (section 7.4). |
| `mouse.middle_click_paste` | bool | false | A middle click pastes the primary selection into the query (section 7.4). |
| `limits.items_per_section` | int | 100 | Default item cap per section. |
| `clipboard.sensitive_clear_seconds` | int | 45 | Delay before a `sensitive` copy is cleared (section 6.3). |
| `clipboard.copy_hide_delay_ms` | int ms, 0 or more | 0 | Keep the window shown this long after a `copy`, 0 disables it (section 6.3). |
| `plugin_paths` | list of paths | empty | Directories searched for plugin libraries, in order. A leading `~` is expanded. |
| `instances` | list | empty | Ordered instance list. Order defines section priority. |
| `instances[].name` | string `[a-z0-9_-]+` | required | Unique instance identifier. Also names its private directory. |
| `instances[].title` | string | `name` | Section header text. |
| `instances[].plugin` | string | required | Plugin library base name, or a value a privileged plugin claims ([`0006-privileged-plugins.md`](0006-privileged-plugins.md) section 2), such as `builtin` (section 9). |
| `instances[].max_items` | int | `limits.items_per_section` | Item cap for this instance's section. |
| `instances[].private_dir` | `temporary` or `persistent` | `temporary` | Kind of the instance's private directory (section 6.2). |
| `instances[].show_highlights` | bool | false | Show the highlights the instance's items carry (section 7.3). |
| `instances[].triggers` | list | required | Each entry has `match` (`any`, `prefix`, `regex`) and `pattern` (required unless `any`). |
| `instances[].triggers[].completion` | string | none | Query that the `help` command offers for a `regex` trigger (section 9). |
| `instances[].settings` | mapping | empty | Opaque to the host. Values are strings or lists of strings. Nested mappings are errors. A privileged plugin's instance takes a tree instead (0006 section 3). |

- Every `int` is a decimal integer from 1 to 2147483647. A `number` is written as decimal digits with an optional fraction, such as `0.25`, without sign or exponent. A `bool` is the plain scalar `true` or `false`.
- A `plugin_paths` entry must be absolute after `~` expansion.
- `instances` and each instance's `triggers` must be lists of mappings. `triggers` needs at least one entry.
- `name`, `title` and `plugin` are non-empty. Names are unique across instances.
- A `plugin` value contains no `/`. A value a privileged plugin claims must be one it accepts, and `<root>.` with an empty rest is always an error (0006 section 2).
- `pattern` is a non-empty string for `prefix` and `regex`, and an error for `any`. An invalid regex is an error on the `pattern` line that reports the PCRE2 error offset. `\C` is invalid, since it could split a UTF-8 sequence in a capture.
- `completion` is a non-empty string on a `regex` trigger and an error on any other, whose pattern already serves as its completion or which has none. It is not checked against the pattern and may lead to another trigger of the instance. Routing ignores it.

Example:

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

- A configuration diagnostic has the form `<config file path>:<line>: <message>`, with 1-based lines, or `<config file path>: <message>` when no line applies.
- Validation reports every error it finds. A YAML syntax error ends parsing and is the only diagnostic of that attempt.
- On startup, an invalid configuration does not stop the host. It runs with no instances and shows the configuration errors as host diagnostics (section 7.6). IPC commands keep working, `reload` included.
- On `reload`, the new configuration is fully parsed and validated before anything changes. If it is invalid, the running instances stay untouched, the host diagnostics are replaced by its errors, and the client receives them in an `error` response.
- A valid reload destroys all instances (section 10.7), unloads all libraries, then loads and creates the new set in configured order. A non-empty query then starts a new generation in the new set.
- A `plugin` value a privileged plugin claims never loads a library (0006 section 2). Every other value is a base name: `foo` refers to the file `foo` plus the platform's shared library suffix. A library comes from the first `plugin_paths` directory that contains its file. A file that fails to load does not fall through to later directories.
- An instance whose library is missing, fails to load, has a mismatched ABI version or an invalid descriptor (section 10.2), or fails creation is disabled and becomes a host diagnostic of the form `instance <name>: <reason>`, with `create failed` as the reason for a failed creation. It does not prevent other instances from loading. `reload` reports such failures in its `error` response after completing the load, which includes the outcome of every `create`. The host waits for those outcomes without blocking its UI thread and takes no further IPC command until it has responded.

### 8.4 Example configuration

`keyboard-launcher --print-example-config` writes an example configuration for bootstrapping a user's own.

- It takes no lock, contacts no host, opens no display connection and reads neither the configuration file nor the environment. It exits `0`, or `1` with a diagnostic on stderr when writing to stdout fails. A further argument is a usage error (exit `2`).
- The output is UTF-8 YAML that passes sections 8.1 and 8.2 unchanged. It depends only on the build, which means one binary always prints the same bytes.
- Every top-level key appears with its default value. `window.top` shows `0.33`, since one third has no exact decimal form.
- `plugin_paths` holds one absolute placeholder path with a comment asking the user to replace it. Until then, every bundled instance fails to load as in section 8.3, while the built-in sources work.
- `instances` lists one instance per bundled plugin compiled into the binary, then the single `builtin` instance of [`0007-builtin.md`](0007-builtin.md) section 6. Plugins not compiled in are absent from the example configuration.
- Bundled instances follow the plugin table of [`0002-bundled-plugins.md`](0002-bundled-plugins.md) section 1, except that `calc` comes before every instance with an `any` trigger. Each one uses its plugin's example trigger and sets every required setting to an example value. Optional settings appear only where the default likely needs changing.
- Comments explain only non-obvious values, such as a regex, a placeholder or a unit, and are at most two lines long. They stay in the source language, since the output is a file the user edits rather than window text.

## 9. Built-in sources

The built-in commands `help`, `quit` and `reload` are served by the `builtin` source, specified in [`0007-builtin.md`](0007-builtin.md).

## 10. Plugin ABI

### 10.1 General rules

- The interface is plain C. No C++ types, Qt types, exceptions or RTTI cross the boundary.
- Strings cross as UTF-8 pointer plus byte length. An empty string means the field is absent, except for captures, which carry their own set state (section 7.1).
- Every string the host passes to a plugin has a non-null pointer and a NUL byte at position length, which the length does not count. Plugins can therefore hand paths, settings and captures directly to C interfaces. Strings a plugin passes to the host are read by length only and need no terminator.
- Memory is never freed by the side that did not allocate it. Data passed host to plugin is valid for the duration of the call. Data passed plugin to host is copied before the call returns.
- Versioning is strict: the library exports a single ABI version number and the host loads only libraries whose version equals its own. Any ABI change increments the version.

### 10.2 Entry point

The library exports exactly one well-known symbol returning a static descriptor containing:

- The ABI version.
- The plugin identifier, human-readable name and a one-line description.
- The function table for `create`, `destroy`, `query`, `invoke`, `visible` and `submit`. The `visible` entry may be null when the plugin has no use for visibility hints, and `submit` when it offers no `prompt` action.

The host reads the ABI version before any other field, since the rest of the layout belongs to that version. A descriptor is invalid when another entry is null, or when a string exceeds the length limit (section 10.8) or is not valid UTF-8.

### 10.3 Host services

The host passes a service table to `create`, plus an opaque instance token valid until `destroy` returns. Services:

| Service | Callable from | Meaning |
|---|---|---|
| read setting | any thread | Look up a settings key as a string or a list of strings. |
| setting count | any thread | Number of values of a settings key, 1 for a string and 0 for an empty list. Reports an absent or null key as absent, which tells it apart from an empty list. |
| item cap | any thread | Effective item cap of the instance's section, letting the plugin stop searching early. |
| private directory | any thread | Path of the instance's writable directory (section 6.2). |
| config directory | any thread | Directory containing the configuration file, for resolving relative paths in settings. |
| expand path | any thread | Expand a leading `~` in a path into a plugin buffer. |
| follow up | worker, during `invoke` | Hand over the follow-up action (section 10.6). A later call replaces an earlier one. |
| log | any thread | Emit a diagnostic line on stderr tagged with the instance name. Control bytes are escaped as `\xNN`, which keeps each message on one line. |
| is canceled | any thread | True once a generation is superseded. |
| wait | any thread | Block for a given duration. Returns true when the time is up, or false as soon as the generation is canceled, including immediately if it already is. Lets plugins debounce or retry without polling. |
| set layout | any thread | Set the section layout for a generation. |
| push items | any thread | Append a batch of items to a generation's section. |
| set image | any thread | Replace the image of an item identified by (generation, key). |
| diagnostic | any thread | Report a plugin diagnostic for a generation (section 7.6). Empty or invalid UTF-8 messages and calls beyond the limit are discarded. |
| parse YAML | any thread | Parse a YAML source buffer or file into a read-only document (section 10.9). |
| read YAML | any thread | Walk a document's nodes (section 10.9). |
| free YAML | any thread | Release a document (section 10.9). |
| translate | any thread | Translate a message with plural selection and placeholders into a plugin buffer ([`0003-i18n.md`](0003-i18n.md) sections 3 and 4). |
| filter match | any thread | Tell whether a filter text matches a list of fields. |
| filter rank | any thread | Tell whether a filter text matches a list of fields and how closely. |
| language | any thread | Preferred language tag at an index, in order, or the end of the list ([`0003-i18n.md`](0003-i18n.md) sections 2 and 4). |

- Every generation-scoped service takes the instance token and a generation number.
- Calls for superseded generations are accepted and discarded. Plugins never need to synchronize with the host to avoid stale updates.
- A pushed item that violates section 6 is dropped and logged, and the rest of its batch is kept. Violations are a missing key or title, a key already pushed in that generation, a non-empty image with an unknown kind, a `file` image that is not an absolute path, a `buffer` image whose width, height or payload length breaks section 6.2, an `svg` image above its length limit, a `text` image above its length limit, an image payload beyond the generation's image payload quota, an action without a label, an unknown action kind, `spawn` without argv or with an empty program, `prompt` without exactly two non-empty payloads or from a plugin without `submit`, any other kind without exactly one non-empty payload, invalid UTF-8, or a limit from section 10.8 exceeded.
- The `sensitive` flag is ignored on kinds other than `copy`, and `cwd` on kinds other than `spawn`. Unknown flag bits on items and actions are ignored.
- `set image` for a key not in the generation's section, such as one beyond the item cap, is discarded. So is one with an image that would make the item a violation, which also gets logged.
- The image kind is ignored when the image payload is empty, which leaves the fallback image. Width and height are ignored on kinds other than `buffer`.
- Accepted `buffer` and `svg` payloads of a pushed item or a `set image` count their bytes toward the image payload quota of their (instance, generation). Replacing or dropping an image doesn't return its bytes to the quota. An item or `set image` whose payload would exceed it is a violation, while later, smaller payloads may still fit.
- `expand path` replaces a `~` that is the whole path or followed by `/` with the home directory of section 3.2. Every other path, including `~user` forms and relative paths, comes back unchanged. The output follows the buffer contract of the translate service ([`0003-i18n.md`](0003-i18n.md) section 4): UTF-8 plus a NUL, written only when the buffer holds both, and the length without the NUL returned either way. Invalid UTF-8 or a result above the string length limit (section 10.8) yields an empty result and 0, and is logged.
- `filter match` splits the filter on characters with the Unicode `White_Space` property into terms and matches when every term occurs as a substring of at least one field. Terms and fields compare after Unicode simple case folding (`CaseFolding.txt` statuses C and S), independent of locale and without normalization, which keeps precomposed and decomposed forms apart. Bytes outside valid UTF-8 stay unfolded and compare exactly. A filter without terms matches. Strings are read by length, a null string counts as empty, and a null field list as no fields. Only a filter without terms matches no fields, which tells a plugin whether a filter has any term.
- `filter rank` matches exactly when `filter match` does. When it matches, it also gives two counts: the terms whose best occurrence is a whole word, and the terms whose best occurrence is a word prefix.
- Each term counts in exactly one tier, using its best occurrence across all fields. Whole word beats word prefix, which beats substring.
- A word boundary is the edge of a field, a `White_Space` character, a character of the Unicode general category P (punctuation) or an ASCII punctuation character, judged on the folded text. The ASCII set adds the symbols Unicode files under S, such as `$`, `+` and `|`. Every other character, and every byte outside valid UTF-8, is a word character.
- A whole-word occurrence has a boundary on both sides. A word-prefix occurrence has one only before it.
- A filter without terms matches, with both counts at 0.
- A generation remains current for an instance until the next query routed to that instance or a query that no longer selects it.

### 10.4 Threading and lifecycle of a query

- Each instance owns one dedicated worker thread. All calls into an instance (`create`, `query`, `visible`, `invoke`, `submit`, `destroy`) run serially on that thread in enqueue order. Plugin state touched only from these calls needs no locking.
- `create` is the first call. When it fails, no further call reaches the instance, `destroy` included. The plugin releases its partial state before returning.
- A new generation that selects an instance marks the instance's previous generation canceled and enqueues a `query` call. A queued, not yet started `query` call is replaced, and queued `visible` calls of older generations are discarded.
- `query` receives the generation number and match context, pushes items via host services and returns when it is done. Returning ends item pushing for that generation. Later `push items` calls for it are discarded.
- `set image`, `set layout` and `diagnostic` stay valid after `query` returns, until the generation is superseded. This lets plugin-owned background threads deliver thumbnails late.
- The host coalesces incoming pushes and image updates into display updates. Arrival order within a section is preserved.

### 10.5 Visibility hints

- Whenever the set of displayed items of an instance's section changes (scrolling, window resize, items arriving), the host enqueues `visible(generation, keys)`. The keys are the complete current set in display order, not a delta, and include a host-defined margin beyond the viewport.
- At most one `visible` call waits per instance. A newer set replaces a queued one.
- A `visible` call cannot run while `query` is still running for that instance. Plugins that want early hints return from `query` quickly and do slow work such as thumbnailing on their own threads.
- Hints are advisory. The plugin may prioritize, defer or skip image work for keys outside the set. Correctness never depends on them.

### 10.6 Invoke

- Activating an `invoke` action marks the instance's current generation canceled and enqueues `invoke(action id, item key)` on the instance's worker.
- `invoke` returns a disposition: hide the window, keep it shown or keep its results. Any other value hides. When kept shown, the host re-runs the current query as a new generation. When results are kept, the generation the activation canceled becomes current again, unless another generation started meanwhile. Its section, selection and view stay as they were. Item pushes stay closed, images and plugin diagnostics are accepted again, and those sent while it was canceled are lost, except as below. The host then repeats the section's last visibility hint, which lets the plugin deliver images again.
- Diagnostics the plugin reports during `invoke` for the generation the activation canceled are held. That generation is the one of the plugin's latest `query`. When results are kept, they appear after the generation's earlier diagnostics, within the same limit. Under any other disposition, or when a `set_query` follow-up runs, they are discarded. This lets an `invoke` that fails report why without re-running the query.
- During `invoke`, the plugin may hand the host one follow-up action of any kind except `invoke` and `prompt` through a host service. The host copies the action at that point (section 10.1). Once `invoke` returns, the host runs the follow-up as if the user had activated it, except that a `spawn`, `open` or `copy` follow-up leaves the window to the disposition instead of hiding it. A `set_query` follow-up starts its own generation, and the host ignores the disposition. This allows lazy payloads, such as a secret fetched only on activation, and a fallback to a process start that keeps the results in view.
- Submitting a prompt (section 7.7) marks the instance's current generation canceled and enqueues `submit(action id, item key, input)` on the instance's worker. Everything else above applies to `submit` as to `invoke`: dispositions, held diagnostics and the follow-up.
- The input is the entered text as UTF-8, valid until `submit` returns. The plugin keeps no reference to it and wipes any copy it makes once it no longer needs it.
- Plugins never start processes or touch the clipboard on behalf of the host. Effects that need those use declarative actions.

### 10.7 Destroy

- The host discards queued `query` and `visible` calls, enqueues `destroy`, marks the current generation canceled and waits for the worker thread to finish. Queued `invoke` and `submit` calls still run before `destroy`.
- Before `destroy` returns, the plugin must stop and join every thread it started. After `destroy` returns, the instance token is invalid and a temporary private directory is removed (section 6.2).

### 10.8 Trust and failure

- Plugins are trusted code running in the host's address space. A crash or deadlock in a plugin is a crash or hang of the host. This is accepted in exchange for zero IPC overhead and a single ABI contract.
- Plugin-supplied lengths and counts never corrupt host memory. The host checks each one against the limits below before allocating or computing a size, uses overflow-checked size arithmetic, and validates its own copy rather than rereading plugin memory. A violating item is dropped (section 10.3). Any other violating call is discarded and logged.
- A length or count within the limits that exceeds the plugin's actual buffer still makes the host read past it. That is a plugin defect under the trust model above. It can crash the host but never write outside host-owned memory.
- A batch is read up to the remaining item cap of the section (section 7.2). Entries beyond it are never accessed.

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

- The host never blocks its UI thread on a plugin call, with one exception: `destroy` during reload and quit.

### 10.9 YAML documents

The host parses YAML for plugins, which lets plugin-owned files follow the same rules as the configuration without each plugin bundling a parser.

- The source is either a buffer or a file path. A relative path resolves against the config directory. A missing or unreadable file, or a source above the size limit, is an error without a line.
- Parsing applies the rules of section 8.1 except unknown keys, whose meaning only the plugin knows: duplicate keys within one mapping are errors, anchors, aliases and merge keys are resolved, every scalar must be valid UTF-8 without NUL bytes, and a null value stays distinct from a quoted `""`.
- A failed parse returns no document and one error, with a 1-based line where one applies and a message. A syntax error ends parsing, as in section 8.3. The plugin formats its own diagnostic from both, such as `<file>:<line>: <message>`.
- A document is a read-only tree. Each node is a mapping, a sequence, a scalar or a null, and carries its 1-based source line. A mapping entry's line is that of its key, and a value without any source text, such as an empty list entry, takes its parent's line. Mapping entries keep document order and expose their key. Sequence entries keep document order.
- Strings read from a document stay valid until the document is freed. A document is independent of generations and may be read from any thread.
- The plugin frees every document it parsed. Documents still held when `destroy` returns are freed by the host.

## 11. Illustrative plugin behaviors (non-normative)

### 11.1 Video files

The bundled `mpv` plugin ([`0002-bundled-plugins.md`](0002-bundled-plugins.md) section 3) follows this pattern.

- The instance triggers on `any` and matches the query against relative paths under its configured root.
- It sets layout `grid` and pushes items immediately with a generic video icon.
- The instance is configured with a persistent private directory. Thumbnails are generated there on a plugin-owned thread pool, reused across restarts when still valid for the source file, and delivered via `set image`. The pool works on the latest visibility set first and generates nothing for keys that never became visible.
- The default action plays the video. Further actions include `open` for the containing directory.

### 11.2 Desktop entries from fixed directories

The bundled `desktop-entries` plugin ([`0002-bundled-plugins.md`](0002-bundled-plugins.md) section 10) follows this pattern.

- The instance triggers on regex `\.(.*)`. The query `.` lists all entries. `.ste` filters by capture 1 over the entries' names.
- It reads `*.desktop` files from its configured directories only. It never consults XDG paths.
- The default action is `spawn` with argv derived from `Exec=`, after unquoting and field-code expansion per the Desktop Entry Specification. Desktop actions follow as further `spawn` actions.

## 12. Rejected alternatives

- Global shortcuts were rejected because they are unreliable under Wayland, including through XWayland.
- Native Wayland (including layer-shell) was rejected because focus and placement guarantees are not universally available.
- Out-of-process plugins over pipes were rejected because of per-keystroke serialization cost and a second contract to maintain.
- Embedded scripting (Lua, Python) was rejected because it means a scripting API surface to freeze, and Python is excluded outright.
- Broadcasting every query to every plugin was rejected because routing is invisible and costs a call per plugin per keystroke.
- Host-side frecency was rejected because ordering must stay deterministic and configured.
- Size-prefixed, append-only ABI structs were rejected for now in favor of strict versioning, since the plugin set is small and recompiling is cheap.
- Passing plugins the home directory instead of an `expand path` service was rejected because every plugin would repeat the `~` rules.
- A filter helper header for bundled plugins alone was rejected because out-of-tree plugins get only the ABI header and would repeat the filter rule.
- Encoded raster payloads such as PNG or JPEG, and further pixel formats, were rejected to keep a single in-memory raster form. A plugin decodes to `RGBA8` itself or writes a file to its private directory.
- Width and height in a header inside the `buffer` payload were rejected because a byte convention can't be checked by a compiler. A row stride was rejected because tightly packed rows leave a single length rule.
- Releasing replaced or dropped payload bytes from the quota was rejected because the host would need to track which copies are still referenced, while a generation's lifetime already bounds the counter.
- A scheme prefix such as `text:` inside the image string was rejected because icon theme names may contain `:`, which makes the kind a guess.
- A separate glyph field next to the image was rejected because two fields would describe one slot, and `set image` could not switch between them.
- Cropping grid images to the thumbnail's aspect ratio was rejected because logos and banners lose most of their content.
- An item flag marking its image as pending was rejected because the host can't verify that an image will arrive, and a plugin's own pending image conveys the same.
- Host-scheduled debouncing, where the host holds back `query` calls, was rejected because it needs main-thread timers and rules for what a held-back section shows.
- Diagnostics as items without actions were rejected because they would be selectable, count against the item cap and get elided like subtitles.
- A YAML event stream for plugins was rejected because every plugin would rebuild the nesting state that a tree already holds.
- Syntax-only YAML checking for plugins was rejected because every plugin would repeat the duplicate key, UTF-8 and NUL checks of the configuration.
- A build-time or executable-relative `plugin_paths` value in the example configuration was rejected until install rules exist, since neither location is defined yet.
- Listing plugins not compiled into the binary in the example configuration was rejected because their instances would fail to load in a fresh configuration.
- Writing the example configuration into the config directory was rejected because overwriting an existing file needs a policy, and a redirect leaves that choice to the user.
- An instance-level help completion key was rejected because it could conflict with the instance's own `prefix` triggers.
- Secret input typed into the query was rejected because the query is shown in plain text and routed to every matching trigger.
- Masking the query instead of a separate prompt mode was rejected because the masked text would still pass through routing and reach other instances' `query` calls.
- Passing prompt input as an extra `invoke` argument was rejected because it changes the entry every plugin implements, while a nullable `submit` concerns only plugins that prompt.
- Help completions as a setting of the `help` instance were rejected because they sit far from the trigger they start, and renaming an instance would break them silently.
- A fatal exit on an invalid startup configuration was rejected because the error would only reach stderr, which a compositor-started host rarely shows.
- A debounce delay declared in the plugin descriptor was rejected because it delays every trigger of an instance, including ones that should answer instantly.
- An action menu drawn inside the result area was rejected because a window with one or two rows can't hold the menu below its item.
- Growing the window while the action menu is open was rejected because the frame would jump on every Alt tap.
- A hover tooltip for elided text was rejected because hover already selects, and selection-bound full text serves keyboard users too.
- A footer block for elided text that reserves its room was rejected because it would leave an empty strip.
- A full-text popup below the selected item, shown after a 400 ms rest, was rejected because it covered the next row or grid row.
- A footer block that shrinks the result view below the height cap was rejected because the rows jumped by its height whenever the selection moved between elided and unelided items.
- A footer block that overlays the bottom of the result area was rejected because it hid rows, the selected item's own texts included.
- Grid completions in the footer for list items too were rejected because the row already shows them.
- Grid completions in the full-text block were rejected because the block would come and go with every selection move, resizing the window.
- "complete to" before a grid completion in the footer was rejected because the words take the room the completion needs.
- Expanding the selected cell in place was rejected because the result area clips it in the last shown row.
- Scrolling elided text as a marquee was rejected because it is animation and slow to read.
- A draggable scroll thumb with a clickable track was rejected because pointer dragging does not scroll, and the wheel and keyboard already reach every row.
- A scroll indicator that hides after a pause in scrolling was rejected because the idle window would no longer show that more results exist.
- Letting the click that closes the action menu also act on what it hits was rejected because Wayland compositors may swallow the click that dismisses a grabbing popup, and the behavior would differ between platforms.
