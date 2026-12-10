# keyboard-launcher: bundled plugins

Revision 6, 2026-12-10. Base specification: [`0001-initial.md`](0001-initial.md). Implementation part: [`0002-bundled-plugins-impl.md`](0002-bundled-plugins-impl.md).

> **Partly a draft.** Sections 3 (`mpv`) and 9 (`unicode`) are ready for implementation. Every other plugin section still collects rough ideas and must not be implemented before its own revision.

## 1. Scope

This specification defines the plugins shipped with keyboard-launcher. Each is a plugin library under the 0001 ABI (0001 section 10). The `help` source is a built-in and is specified in 0001 section 9. Trigger patterns in the examples are suggestions; the configuration decides them.

| Plugin | Purpose |
|---|---|
| `mpv` | Search, random picks and playback of a video library in mpv. |
| `freerdp` | Launch preconfigured FreeRDP connections. |
| `dns` | DNS lookup by record type. |
| `virsh` | List, start and stop libvirt domains and open their console. |
| `pass` | Credentials from one Secret Service collection. |
| `calc` | Inline evaluation of arithmetic expressions. |
| `unicode` | Name and character of a code point given as `U+` notation. |

## 2. Common rules

### 2.1 Filter

- The filter text is split on ASCII whitespace into terms. An item matches when every term occurs in the item's filter fields.
- ASCII letters compare case-insensitively; all other bytes compare exactly. No locale or Unicode folding is involved.
- An empty filter matches every item.
- Matching never reorders. Items keep the order each plugin defines.

### 2.2 Settings

- Integer settings are decimal strings. A malformed or out-of-range value fails `create` with a diagnostic.
- Path settings expand a leading `~`. Relative paths resolve against the config directory (0001 section 10.3).

### 2.3 Texts

- User-facing texts, including item outcomes and diagnostics, follow [`0003-i18n.md`](0003-i18n.md).

### 2.4 Unavailable backends

- When a plugin's backend is unreachable (no socket, no daemon, no bus service), the query reports a plugin diagnostic (0001 section 7.6) that states the problem. The cause is logged.
- A backend failure never fails `create`. The plugin tries again on the next query.

## 3. mpv

Searches a video library, draws random picks from it and plays videos in mpv, which it reaches through mpv's JSON IPC socket (`--input-ipc-server`).

| Setting | Default | Meaning |
|---|---|---|
| `root` | required | Library directory, scanned recursively. |
| `extensions` | none | File extensions considered, without the dot, ASCII case-insensitive. |
| `socket` | required | Path of mpv's IPC socket. |
| `player` | `mpv` | Player argv prefix. |
| `random_prefix` | `mpv random` | Leading words that select random mode. |
| `random_count` | 12 | Number of distinct picks per random query. |
| `status_query` | `mpv` | Words that select the status item. |
| `timeout_ms` | 200 | Deadline for one IPC exchange. |

### 3.1 Library

- The library holds every regular file below `root` whose extension is listed. Symbolic links to files are followed, symbolic links to directories are not. Unreadable directories are skipped and logged.
- Without `extensions`, or with an empty list, search and random queries yield no items and report a plugin diagnostic that says so. `create` does not fail.
- The library is scanned on the first search or random query and kept for the instance's lifetime. A reload therefore rescans. A missing or unreadable `root` reports a plugin diagnostic, and the next query scans again.
- A file's relative path is its path relative to `root`. Its name is the last path component without extension.

### 3.2 Queries

The instance triggers on `any`. The plugin splits the query on ASCII whitespace into words and selects one of three modes. Mode selection compares whole query words with the words of `status_query` and `random_prefix`, ASCII case-insensitively.

- Status mode applies when the words equal the words of `status_query`. A status item comes first, followed by the search results for the same words. When mpv is unreachable, the status item is replaced by a plugin diagnostic (section 2.4).
- Random mode applies when the leading words equal the words of `random_prefix`. The remaining words filter the candidates. Each generation draws `random_count` distinct items uniformly among the matching files, or all of them when fewer match, and pushes them in draw order.
- Search mode applies otherwise. Every word filters the library, and results are ordered bytewise by relative path.
- The filter (section 2.1) runs over the relative path without extension. A word only has to occur somewhere in it, across punctuation and word boundaries. `encore`, `remaster live` and `2019 par` match `Concerts/[Live 2019]-Encore (Remastered) part 2`, while `remastered3` doesn't.
- The layout is `grid` in every mode.
- Only status mode contacts mpv. The plugin connects per query and per invoke and keeps no connection open in between.

A random item's completion is the current query with its trailing whitespace toggled: a query ending in a space loses one, any other query gains one. Tab therefore changes the query and starts a new draw, just like typing and removing a space. Search items carry no completion.

### 3.3 Video items

- The key is the relative path, the title is the name and the subtitle is the relative path.
- Actions in order are listed below. The first three return "hide".

| Label | Kind | Effect |
|---|---|---|
| Play | `invoke` | Sends `quit` to a reachable mpv, then hands over a follow-up `spawn` of `player` plus `--input-ipc-server=<socket>` plus the absolute path. |
| Add to playlist | `invoke` | Sends `loadfile <absolute path> append-play`. When mpv is unreachable, behaves as Play. |
| Play in a loop | `invoke` | As Play, with `--loop-file=inf` before the path. |
| Open directory | `open` | Absolute path of the containing directory. |

- Replacing waits after `quit` until the socket refuses connections or no longer exists, bounded by `timeout_ms`. Otherwise the exiting mpv could remove the socket of its successor. After the deadline the plugin logs and spawns anyway.
- An error reply or timeout of `loadfile` is logged and nothing is started.

### 3.4 Status item

- The status item reads `media-title` and `pause`. Its title is the media title, its subtitle states whether playback is paused, and its image is the icon theme name `media-playback-pause` while playing or `media-playback-start` while paused.
- Its only action, "Toggle pause", is an `invoke` that cycles `pause` and returns "keep shown". The re-run query then shows the new state.

### 3.5 Thumbnails

Thumbnails are a build option. Without it, every video item keeps the icon theme name `video-x-generic`.

- Items are pushed at once with `video-x-generic` and receive their thumbnail through `set image`. Thumbnails are generated on plugin-owned threads, the latest visibility set first, and only for keys that became visible.
- A thumbnail is a PNG of the frame at 10 % of the video's duration, fitted within 512 by 512 pixels.
- Thumbnails live in the private directory under a name that depends only on the source file: the 16 lowercase hex digits of the 64-bit FNV-1a hash of the absolute path, plus `.png`. A persistent private directory (0001 section 6.2) keeps them across reloads and restarts.
- A thumbnail is valid while its modification time equals that of the source file. The plugin writes a new one under a temporary name in the same directory, sets its modification time and renames it into place.
- A failed generation is logged and not retried during the instance's lifetime. The item keeps its icon.

A typical instance has a single `any` trigger and `private_dir: "persistent"`.

## 4. freerdp

Launches connections from a static list.

| Setting | Default | Meaning |
|---|---|---|
| `file` | required | Path of the connection file. |

The connection file is YAML:

```yaml
connections:
  - name: "work-pc"
    description: "Office workstation"
    argv: ["xfreerdp", "/v:10.0.0.5", "/u:me", "/dynamic-resolution"]
  - name: "lab"
    argv: ["wlfreerdp", "/v:lab.lan"]
```

| Key | Required | Meaning |
|---|---|---|
| `connections[].name` | yes | Unique display name. |
| `connections[].description` | no | Subtitle. |
| `connections[].argv` | yes | Complete command line including the client executable. |

- The file is read during `create`. Unknown keys, duplicate names, an empty `argv` or a parse error fail `create` with a diagnostic that includes the line. 0001 section 8.3 then surfaces it in the `reload` response.
- Items appear in file order, filtered by capture 1 over name and description. Without a filter, all connections are shown.
- The subtitle is the description, or `argv[0]` when there is none. The argv itself is never displayed, since it may hold credentials.
- The only action is `spawn` of `argv`.

Example trigger: regex `rdp(?:\s+(.*))?`.

## 5. dns

Looks up records with the syntax `dns <type> <domain>`.

| Setting | Default | Meaning |
|---|---|---|
| `debounce_ms` | 300 | Wait before a lookup starts. |
| `timeout_ms` | 2000 | Deadline for one lookup. |

- The instance has two triggers. The lookup trigger captures type (1) and domain (2). The suggestion trigger captures an optional partial type (1), which must end the query.
- Supported types are `A`, `AAAA`, `CAA`, `CNAME`, `MX`, `NS`, `PTR`, `SOA`, `SRV` and `TXT`, matched case-insensitively. For `PTR`, an IPv4 or IPv6 literal is converted to its reverse name.
- On the suggestion trigger, the plugin lists the supported types whose name starts with the partial type. Each completion is the query with the partial type replaced by the full type plus a trailing space.
- Lookups go to the system's configured recursive resolvers. The hosts file and other name service sources are not consulted.
- On the lookup trigger, `query` first calls the host's `wait` service with `debounce_ms` (0001 section 10.3) and returns without a lookup if the generation was canceled meanwhile. Only the latest query of a typing burst therefore reaches the network. Type suggestions are pushed without waiting. A lookup still in flight when canceled is abandoned.
- Each answer record becomes one item in answer order. The title is the record data in presentation format, with TXT strings concatenated unquoted. The subtitle is type, TTL and owner name. The only action is `copy` of the title.
- An unknown type, a non-success response code (such as `NXDOMAIN` or `SERVFAIL`), an empty answer or a timeout yields one action-less item stating the outcome.

Example triggers: regex `dns\s+(\S+)\s+(\S+)` (lookup), regex `dns(?:\s+(\S*))?` (suggestion).

## 6. virsh

Manages libvirt domains through the libvirt API.

| Setting | Default | Meaning |
|---|---|---|
| `uri` | `qemu:///system` | libvirt connection URI. |
| `viewer` | `virt-viewer` | Viewer argv prefix. |

- A query lists all defined domains, active and inactive, sorted bytewise by name and filtered by capture 1 over the name.
- The subtitle is the domain state (running, paused, shut off, crashed, and so on).
- Actions in order are: viewer (default; `spawn` of viewer plus `--connect <uri> <name>`), then "Boot" if the domain is not running, then "Shut down" if it is running. Boot and shut down are `invoke` actions that return "keep shown".
- "Shut down" requests a guest shutdown. It never forces power off.
- A failed boot or shutdown is logged. The re-run query shows the resulting state.

Example trigger: regex `vm(?:\s+(.*))?`.

## 7. pass

Reads credentials from exactly one Secret Service collection on the session bus (`org.freedesktop.secrets`).

| Setting | Default | Meaning |
|---|---|---|
| `collection` | required | Collection label, or a D-Bus object path when the value starts with `/`. |
| `subtitle_attribute` | `username` | Attribute shown as subtitle. |

- Only the configured collection is ever accessed. A label that matches no collection or several collections yields one action-less item describing the problem.
- A query lists the collection's items by label and attributes, without retrieving any secret. The order is bytewise by label, filtered by capture 1 over the label and attribute values.
- The default action "Copy secret" is an `invoke` that fetches the secret and hands over a follow-up `copy` with `sensitive` set (0001 sections 6.3 and 10.6). If the item has the subtitle attribute, a declarative `copy` of that attribute follows as a second action.
- If the item or collection is locked, `invoke` requests an unlock and waits for the service's prompt to complete. A dismissed prompt returns "hide" without a follow-up.
- The session uses the `plain` algorithm and is closed after each retrieval. The plugin overwrites its copy of the secret once it has handed over the follow-up, before `invoke` returns.
- A secret whose content is not valid UTF-8 is not copied; the plugin logs this.

Example trigger: regex `pass(?:\s+(.*))?`.

## 8. calc

Evaluates the whole query as an arithmetic expression, without a prefix. The plugin has no settings.

- Numbers are decimal with an optional fraction after `.` and an optional exponent (`2.5`, `.5`, `1e-3`). The decimal separator never depends on the locale.
- Operators, from lowest to highest precedence, are `+ -`, `* /`, unary `-` and `^`. `^` is right-associative and binds tighter than unary minus, so `-2^2` is `-4`. Parentheses group, and whitespace is ignored.
- Functions take one parenthesized argument: `sqrt`, `cbrt`, `abs`, `exp`, `ln`, `log` (base 10), `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `floor`, `ceil` and `round`. Angles are in radians. The constants are `pi` and `e`. Names are lowercase and match exactly.
- A query that is not a complete expression, such as `3+` or `sqrt(`, yields no items. This keeps the section absent while the user is typing.
- A complete expression without a finite result, such as `1/0` or `sqrt(-1)`, reports a plugin diagnostic that describes the problem and yields no items.
- Otherwise the plugin pushes one item. Its title is the result and its subtitle is the query. The completion is the result. The only action is `copy` of the result.
- The result text is the shortest decimal that reads back as the same value. It is always a valid expression itself, so Tab followed by more input chains calculations.
- Arithmetic is IEEE 754 binary64 and shows its rounding errors (`0.1+0.2` gives `0.30000000000000004`). A future revision may switch to a decimal arithmetic library that bypasses the FPU entirely for mathematically correct results. libqalculate is a candidate; whether it avoids the FPU is still to be investigated.
- Enter and Tab act on the selected item, which starts on the first non-empty section (0001 section 7.5). The instance belongs above any instance with an `any` trigger in the configuration.

Example trigger: regex `(?=.*\d)[\d\s.+\-*/^()a-z]+`.

## 9. unicode

Looks up one Unicode code point by its `U+` notation. The plugin has no settings.

- Capture 1 holds the hexadecimal digits, matched ASCII case-insensitively. Up to six digits are accepted, leading zeros included.
- A capture that is empty yields no items, which keeps the section absent while `U+` is being typed. A capture with a non-hex character, more than six digits or a value above `10FFFF` reports a plugin diagnostic and yields no items.
- Otherwise the plugin pushes one item with layout `list`. Its key and subtitle are the normalized notation: `U+`, then the value in uppercase hex padded to at least four digits.
- Name data comes from the Unicode version the system provides, which the plugin does not pin.

### 9.1 Title

The title is the first of these that exists:

1. The code point's Name property, which includes the algorithmic names of CJK unified ideographs and Hangul syllables.
2. Its first alias of type `control` in `NameAliases.txt`, such as `CHARACTER TABULATION` for `U+0009`.
3. Its code point label from the Unicode Standard: `<control-0080>`, `<private-use-E000>`, `<surrogate-D800>`, `<noncharacter-FDD0>` or `<reserved-0378>`.

### 9.2 Image

- A code point is printable when its general category is a letter, mark, number, punctuation or symbol (`L*`, `M*`, `N*`, `P*`, `S*`).
- A printable code point gets a `text` image (0001 section 6.2) of the character itself. A combining mark (`M*`) is drawn on `U+25CC DOTTED CIRCLE`, since it has no base to attach to otherwise.
- Every other code point gets no image and shows the fallback.

### 9.3 Actions

| Label | Kind | Payload |
|---|---|---|
| Copy character | `copy` | The code point encoded as UTF-8, without the dotted circle. |
| Copy name | `copy` | The title. |

- Surrogates have no UTF-8 encoding, and `U+0000` would end the text for most clipboard readers. Neither gets "Copy character", which leaves "Copy name" as the default.

Example trigger: regex `(?i)u\+([0-9a-f]*)`.

## 10. Rejected alternatives

- A separate `video-random` plugin was rejected because it duplicated the library scan, filter and actions of `mpv`.
- A single random pick per activation was rejected because a grid of picks offers a choice, and Tab draws again.
- Seek and volume controls were rejected because mpv's own key bindings cover them once its window is up.
- Several library roots were rejected because relative paths would stop being unique keys and unambiguous subtitles.
- A built-in extension list was rejected because which containers count as videos is the user's call.
- Running the `ffmpegthumbnailer` CLI was rejected for the same reason as the `virsh` CLI: helper processes started from a multithreaded host.
- Content-derived thumbnail names were rejected because computing them requires reading the video, which a stable path-derived name avoids.
- Encoding connections as `name = command line` strings in settings was rejected because it needs a quoting mini-syntax.
- Nested mappings in instance settings were rejected because a separate file keeps the host schema flat.
- Driving libvirt through the `virsh` CLI was rejected because it means parsing output and starting helper processes from a multithreaded host.
- Fetching secrets at query time was rejected because it keeps secrets in memory on every keystroke.
- The DH Secret Service session was rejected because it adds a crypto dependency to protect a bus that only the user's own processes can read.
- Implicit multiplication in `calc` (`2pi`) was rejected because it makes `2e5` ambiguous between an exponent and a product with `e`.
- A name table generated into `unicode` at build time was rejected because the system's Unicode library already carries the data, and a pinned copy needs a generator and its own updates.
- The character as the `unicode` subtitle was rejected because a `text` image shows it at icon size, where small marks and punctuation stay readable.
