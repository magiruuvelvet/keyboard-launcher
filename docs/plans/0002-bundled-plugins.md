# keyboard-launcher: bundled plugins

Revision 4, 2026-12-06. Base specification: [`0001-initial.md`](0001-initial.md). Implementation part: [`0002-bundled-plugins-impl.md`](0002-bundled-plugins-impl.md).

> **Draft, not ready for implementation.** This document collects rough ideas. It will be revised once most of the application exists. Do not implement any plugin from it before that revision.

## 1. Scope

This specification defines the plugins shipped with keyboard-launcher. Each is a plugin library under the 0001 ABI (0001 section 10). The `help` source is a built-in and is specified in 0001 section 9. Trigger patterns in the examples are suggestions; the configuration decides them.

| Plugin | Purpose |
|---|---|
| `mpv` | Playback control of a running mpv through its IPC socket. |
| `video-random` | Random pick from a video library, without playback. |
| `freerdp` | Launch preconfigured FreeRDP connections. |
| `dns` | DNS lookup by record type. |
| `virsh` | List, start and stop libvirt domains and open their console. |
| `pass` | Credentials from one Secret Service collection. |
| `calc` | Inline evaluation of arithmetic expressions. |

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

Controls one running mpv through its JSON IPC socket (`--input-ipc-server`). The functionality may later merge into the video files plugin (0001 section 11.1).

| Setting | Default | Meaning |
|---|---|---|
| `socket` | required | Path of mpv's IPC socket. |
| `timeout_ms` | 200 | Deadline for one IPC exchange. |
| `seek_seconds` | 10 | Seek step. |
| `volume_step` | 5 | Volume step in percent. |

- The plugin connects per query and per invoke and keeps no connection open in between.
- A query reads `media-title`, `pause`, `time-pos`, `duration`, `volume` and `mute`. The first item shows the media title, with pause state, position, duration and volume in the subtitle. Its default action toggles pause.
- Control items follow in this fixed order: toggle pause, seek back, seek forward, previous, next, volume down, volume up, toggle mute, stop. Capture 1, if present, filters them by title.
- Every control is an `invoke` action that returns "keep shown". The re-run query then shows the new state.

## 4. video-random

Picks videos at random without playing them. The functionality may later merge into the video files plugin (0001 section 11.1).

| Setting | Default | Meaning |
|---|---|---|
| `roots` | required | Directories scanned recursively. |
| `extensions` | `mkv mp4 webm avi mov m4v` | File extensions considered, case-insensitive. |
| `count` | 1 | Number of distinct picks per query. |
| `player` | `mpv` | Player argv prefix for the default action. |

- The file list is scanned on first query and kept for the instance's lifetime. A reload therefore rescans.
- Each generation draws anew, uniformly among the candidates. Capture 1, if present, restricts the candidates by filter over the full path.
- Items carry the same actions as 0001 section 11.1 (`spawn` of player plus path, `open` of the containing directory, `copy` of the path). A final `invoke` action "Pick another" returns "keep shown".
- Nothing is started without explicit activation.

## 5. freerdp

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

## 6. dns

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

## 7. virsh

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

## 8. pass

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

## 9. calc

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

## 10. Rejected alternatives

- Encoding connections as `name = command line` strings in settings was rejected because it needs a quoting mini-syntax.
- Nested mappings in instance settings were rejected because a separate file keeps the host schema flat.
- Driving libvirt through the `virsh` CLI was rejected because it means parsing output and starting helper processes from a multithreaded host.
- Fetching secrets at query time was rejected because it keeps secrets in memory on every keystroke.
- The DH Secret Service session was rejected because it adds a crypto dependency to protect a bus that only the user's own processes can read.
- Implicit multiplication in `calc` (`2pi`) was rejected because it makes `2e5` ambiguous between an exponent and a product with `e`.