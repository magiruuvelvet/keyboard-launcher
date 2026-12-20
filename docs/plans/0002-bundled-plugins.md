# keyboard-launcher: bundled plugins

Revision 47, 2026-12-20. Base specification: [`0001-initial.md`](0001-initial.md). Implementation part: [`0002-bundled-plugins-impl.md`](0002-bundled-plugins-impl.md).

## 1. Scope

This specification defines the plugins shipped with keyboard-launcher. Each is a plugin library under the 0001 ABI (0001 section 10). Trigger patterns in the examples are suggestions, the configuration decides them.

| Plugin | Purpose |
|---|---|
| `mpv` | Search, random picks and playback of a video library in mpv. |
| `freerdp` | Launch preconfigured FreeRDP connections. |
| `dns` | DNS lookup by record type, and conversion of internationalized names. |
| `virsh` | List, boot and shut down libvirt domains and open them in a viewer. |
| `pass` | Credentials from one Secret Service collection. |
| `calc` | Inline evaluation of arithmetic expressions and unit conversion. |
| `unicode` | Code points by `U+` notation, by name or by character. |
| `status-codes` | HTTP or SMTP status codes by number or by name. |
| `uuid` | One random UUIDv7 or UUIDv4 per query. |
| `desktop-entries` | Applications from desktop entry files in configured directories. |

## 2. Common rules

### 2.1 Filter

- An item matches when the host's `filter match` service (0001 section 10.3) accepts the filter over the item's filter fields. Every term has to occur in one of them, compared after Unicode simple case folding.
- An empty filter matches every item, unless a plugin section says otherwise.
- Matching never reorders. Items keep the order each plugin defines.

### 2.2 Settings

- Integer settings are decimal strings. A malformed or out-of-range value fails `create` with a diagnostic.
- Boolean settings are the strings `true` or `false`. Any other value fails `create` with a diagnostic.
- Path settings expand a leading `~` through the host's `expand path` service (0001 section 10.3). Relative paths resolve against the config directory (0001 section 10.3).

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
| `hide_dot_directories` | `true` | Skip directories below `root` whose name starts with `.`. |
| `order` | `bytewise` | Search order of the library: `bytewise`, `filesystem` or `collate` (section 3.2). |
| `collation` | first preferred language | BCP 47 language tag of the `collate` order, empty for the root collation. Read only with `collate`. |
| `socket` | required | Path of mpv's IPC socket. |
| `player` | `mpv` | Player argv prefix. |
| `random_prefix` | `mpv random` | Leading words that select random mode. |
| `random_count` | 12 | Number of distinct picks per random query. |
| `status_query` | `mpv` | Words that select status mode. |
| `timeout_ms` | 200 | Deadline for one IPC exchange. |
| `append_keeps_shown` | `true` | "Add to playlist" returns "keep results" instead of "hide". |

### 3.1 Library

- The library holds every regular file below `root` whose extension is listed. Symbolic links to files are followed, symbolic links to directories are not. Unreadable directories are skipped and logged.
- With `hide_dot_directories`, a directory below `root` whose name starts with `.` is not entered. Files whose name starts with `.` stay listed, and so does a `root` whose own name starts with `.`.
- Without `extensions`, or with an empty list, search and random queries yield no items and report a plugin diagnostic that says so. `create` does not fail.
- The library is scanned on the first search or random query and kept for the instance's lifetime. A reload therefore rescans. A missing or unreadable `root` reports a plugin diagnostic, and the next query scans again.
- A file's relative path is its path relative to `root`. Its name is the last path component without extension.

### 3.2 Queries

The instance triggers on `any`. The plugin splits the query on ASCII whitespace into words and selects one of three modes. Mode selection compares whole query words with the words of `status_query` and `random_prefix`, ASCII case-insensitively.

- Status mode applies when the words equal the words of `status_query`. It shows the status item and the playlist (section 3.4), never search results. When mpv is unreachable, it shows only a plugin diagnostic (section 2.4).
- Random mode applies when the leading words equal the words of `random_prefix`. The remaining words filter the candidates. Each generation draws `random_count` distinct items uniformly among the matching files, or all of them when fewer match, and pushes them in draw order.
- Search mode applies otherwise. Every word filters the library, and results follow `order`.
- `bytewise` orders by relative path bytewise.
- `filesystem` keeps the walk order. A directory's files come in the order the filesystem lists them, then each subdirectory's walk in listing order. The order may change whenever the directory contents change.
- `collate` orders by relative path, one path component at a time, so each directory's subtree stays contiguous. Components compare under the Unicode Collation Algorithm with the CLDR tailoring for `collation`, digit runs by numeric value. Ill-formed UTF-8 compares as U+FFFD, and paths that collate equal fall back to `bytewise`. A tag without collation data falls back to the root collation. `create` logs the tag, where it came from and the collation data that applies. A malformed tag fails `create`.
- The filter (section 2.1) runs over the relative path without extension. A word only has to occur somewhere in it, across punctuation and word boundaries. `encore`, `remaster live` and `2019 par` match `Concerts/[Live 2019]-Encore (Remastered) part 2`, while `remastered3` doesn't.
- The layout is `list` in status mode and `grid` in the others.
- Only status mode contacts mpv. The plugin connects per query and per invoke and keeps no connection open in between.

A random or status mode item's completion is the current query unchanged. Tab therefore re-runs the query (0001 section 7.4), which starts a new draw or refreshes the player state and playlist. Search items carry no completion.

### 3.3 Video items

- The key is the relative path, the title is the name and the subtitle is the relative path.
- Actions in order are listed below. Play and Play in a loop return "hide". Add to playlist returns "keep results" with `append_keeps_shown` and "hide" without it, which leaves a random draw and the view's position in place. This holds when it falls back to Play's follow-up `spawn` too (0001 section 10.6).

| Label | Kind | Effect |
|---|---|---|
| Play | `invoke` | Sends `quit` to a reachable mpv, then hands over a follow-up `spawn` of `player` plus `--input-ipc-server=<socket>` plus the absolute path. |
| Add to playlist | `invoke` | Sends `loadfile <absolute path> append-play`. When mpv is unreachable, behaves as Play. |
| Play in a loop | `invoke` | As Play, with `--loop-file=inf` before the path. |
| Open directory | `open` | Absolute path of the containing directory. |

- Replacing waits after `quit` until the socket refuses connections or no longer exists, bounded by `timeout_ms`. Otherwise the exiting mpv could remove the socket of its successor. After the deadline the plugin logs and spawns anyway.
- An error reply or timeout of `loadfile` is logged and nothing is started.

### 3.4 Status mode

- One IPC exchange reads `media-title`, `pause` and `playlist`. An error reply to any of them counts as mpv not answering.
- The status item comes first. Its title is the media title, its subtitle states whether playback is paused, and its image is the icon theme name `media-playback-pause` while playing or `media-playback-start` while paused.
- An mpv without media reports `media-title` as unavailable. The title then states that nothing is playing.
- While mpv switches entries, the current playlist entry is not the playing one and `media-title` may still describe the entry being left. The title is then the current entry's name.
- The status item's title and every entry name leave out a trailing extension listed in `extensions`, together with its dot, compared ASCII case-insensitively.
- Its first action, "Toggle pause", is an `invoke` that cycles `pause` and returns "keep shown". The re-run query then shows the new state.
- With two or more playlist entries, a second action follows, "Remove from playlist", an `invoke` that sends `playlist-remove current` and returns "keep shown". mpv then plays the next entry, or ends playback when none follows.
- A Next item follows when an entry comes after the current one, then a Previous item when an entry comes before it. Without a current entry, neither appears.
- With two or more playlist entries, one item per entry follows in playlist order. All items count against the item cap.
- Next and Previous each carry a single `invoke` action of the same label that sends `playlist-next` or `playlist-prev` without flags and returns "keep shown". Their subtitle is the name of the entry after or before the current one. Their images are the icon theme names `media-skip-forward` and `media-skip-backward`.
- An entry's name is its `title`, else the last `/`-separated component of its `filename`, else the whole `filename`. An entry item's key is `/playlist/`, its 0-based index, `/` and its `filename`. The `filename` keeps a key bound to one file when the playlist changes between queries. Its title is the name and its subtitle the `filename`. A `filename` below `root` shows relative to it, which leaves out `root` and the `/` after it. The current entry shows the status item's image, the others `video-x-generic`. The current entry's item carries the highlight (0001 section 6.1), every other item none.
- An entry item has two `invoke` actions that return "keep shown". "Jump to" sends `playlist-play-index` and "Remove from playlist" sends `playlist-remove`, each with the index from its key. Removing the current entry behaves as the status item's removal. An entry that moved since the query is not looked up again, and the index then plays or removes whatever entry holds it now.

### 3.5 Thumbnails

Thumbnails are a build option. They apply to video items and to playlist entry items whose `filename` lies below `root`, the latter without a library scan. Without the option, and for every other entry, items keep their icon.

- Items are pushed at once with their icon and receive their thumbnail through `set image`. Thumbnails are generated on plugin-owned threads, the latest visibility set first, and only for keys that became visible.
- A thumbnail is a JPEG of the frame at 10 % of the video's duration, fitted within 512 by 512 pixels.
- Thumbnails live in the private directory under a name that depends only on the source file: the 16 lowercase hex digits of the 64-bit FNV-1a hash of the absolute path, plus `.jpg`. A persistent private directory (0001 section 6.2) keeps them across reloads and restarts.
- A thumbnail is valid while its modification time equals that of the source file. The plugin writes a new one under a temporary name in the same directory, sets its modification time and renames it into place.
- A failed generation is logged and not retried during the instance's lifetime. The item keeps its icon.

A typical instance has a single `any` trigger, `private_dir: "persistent"` and `show_highlights: true`.

## 4. freerdp

Launches connections from a static list.

| Setting | Default | Meaning |
|---|---|---|
| `file` | required | Path of the connection file, a path setting (section 2.2). |
| `icon` | `preferences-desktop-remote-desktop` | Image of every item, an icon theme name or a path (section 4.2). |

The connection file is YAML:

```yaml
connections:
  - name: "work-pc"
    argv: ["xfreerdp", "/v:10.0.0.5", "/u:me", "/p:secret", "/dynamic-resolution"]
  - name: "lab"
    argv: ["/usr/bin/sdl3-freerdp3", "/v:lab.lan"]
```

| Key | Required | Meaning |
|---|---|---|
| `connections[].name` | yes | Unique display name. |
| `connections[].argv` | yes | Complete command line including the client executable. |

### 4.1 Connection file rules

- The file is read during `create`. Every violation below fails `create` with a diagnostic that includes the line. 0001 section 8.3 then surfaces it in the `reload` response.
- Parse errors, a missing `connections` list, unknown keys, a connection without `name` or `argv`, an empty `name`, duplicate names, an empty `argv` and `argv` elements that are not strings are violations. An empty `connections` list is valid.
- The last path component of `argv[0]`, the text after its last `/`, must be `xfreerdp`, `wlfreerdp`, `sdl-freerdp`, `sdl2-freerdp` or `sdl3-freerdp`, each optionally followed by `3`. A directory part such as `/usr/bin/` is allowed and left to spawn (0001 section 6.3).
- The arguments after `argv[0]` must hold exactly one that starts with `/v:` and has a non-empty value, and at most one that starts with `/u:`. Prefixes compare exactly, case included.

### 4.2 Items

- Items appear in file order. The layout is `list`, and items carry no completion.
- Every item has the same image from `icon`. A value containing `/` is a path setting (section 2.2) and becomes a `file` image, any other value an `icon` image, a theme icon name. An empty value fails `create` with a diagnostic.
- The default `preferences-desktop-remote-desktop` is not part of the Icon Naming Specification, which has no remote desktop name. A theme without it leaves the host's fallback image.
- The key and title are the name.
- The subtitle is the `/v:` value, preceded by the `/u:` value and `@` when `/u:` is present with a non-empty value, such as `me@10.0.0.5`. Both values are shown verbatim, a port or domain included.
- When an argument after `argv[0]` starts with `/p:`, the subtitle gains a space and `(⚿)` (`U+26BF SQUARED KEY`), such as `me@10.0.0.5 (⚿)`. The password itself is never displayed.
- Capture 1 filters (section 2.1) over the name and the subtitle without the password hint. Without a filter, all connections are shown.

### 4.3 Actions

| Label | Kind | Payload |
|---|---|---|
| Connect | `spawn` | `argv`. |
| Copy command | `copy` | `argv` as a POSIX shell command line. |

- The command line joins the arguments with single spaces. An argument made only of ASCII letters, digits and the characters `_ @ % + = : , . / -` stays bare. Any other argument, the empty one included, is wrapped in `'` quotes, and each `'` inside it becomes `'\''`.
- The copied command includes a `/p:` argument in plain text. The copy is `sensitive` (0001 section 6.3) exactly when such an argument exists.

Example trigger: regex `rdp(?:\s+(.*))?`.

## 5. dns

Looks up DNS records with the syntax `dns <type> <domain>`.

| Setting | Default | Meaning |
|---|---|---|
| `debounce_ms` | 300 | Wait before a lookup starts. |
| `timeout_ms` | 2000 | Deadline for one lookup, retries included. |
| `icon` | `internet-services` | Image of every item, an icon theme name or a path, with the rules of section 4.2. |

- The default `internet-services` is not part of the Icon Naming Specification. A theme without it leaves the host's fallback image.

### 5.1 Triggers and types

- The instance has two triggers. The lookup trigger captures type (1) and domain (2). The domain ends the query, and only ASCII whitespace separates it from the type. The suggestion trigger captures an optional partial type (1), which ends the query.
- The supported types are `A`, `AAAA`, `CAA`, `CNAME`, `MX`, `NS`, `PTR`, `SOA`, `SRV` and `TXT`, followed by the pseudo-type `IDN` (section 5.8), in this order. They match ASCII case-insensitively, and the plugin always writes them in uppercase.
- The layout is `list` on both triggers. Every item, suggestions and outcome items included, has the same image from `icon`.

### 5.2 Type suggestions

- On the suggestion trigger, the plugin pushes the supported types whose name starts with the partial type, ASCII case-insensitively, in the order of section 5.1. An unset or empty partial type lists all of them. Suggestions are pushed without waiting.
- A suggestion's title is the type. It has no actions, and no subtitle except for `IDN`, whose subtitle states that it converts between Unicode and punycode without a lookup, since it is no record type.
- Its completion is the query with the partial type replaced by the type and a space, such as `dns MX ` for `dns m`. With an unset partial type, it is the query without trailing whitespace, a space, the type and a space.

### 5.3 Lookups

- This section covers every type except `IDN`, which never reaches the network.
- On the lookup trigger, `query` first calls the host's `wait` service with `debounce_ms` (0001 section 10.3) and returns without a lookup if the generation was canceled meanwhile. Only the latest query of a typing burst therefore reaches the network. A lookup still in flight when canceled is abandoned.
- The domain is looked up as an absolute name, a trailing dot accepted. Resolver search domains are never appended.
- A domain with a non-ASCII character goes out in its ACE form (section 5.7). A conversion error counts as a domain that is no valid name. An ASCII domain goes out unchanged.
- For `PTR`, an IPv4 or IPv6 literal is converted to its reverse name under `in-addr.arpa` or `ip6.arpa`. Any other domain goes out unchanged. The queried name is the name actually sent.
- Lookups use class `IN` and go to the system's configured recursive resolvers. The hosts file and other name service sources are not consulted.
- A failure without a usable response reports a plugin diagnostic that states the problem and yields no items. This covers an unknown type, a domain that is no valid name, no configured resolver, unreachable resolvers, the `timeout_ms` deadline and a malformed response. The cause is logged.

### 5.4 Response items

A response yields, in this order:

1. One outcome item when the response code is not `NOERROR`, or when it is `NOERROR` and the answer holds no record of the queried type.
2. One record item per answer record, in answer order. Records of a CNAME chain are included.

- The outcome item's title is the response code's mnemonic from the IANA DNS RCODE registry, shown verbatim and never translated, such as `NXDOMAIN`, `SERVFAIL` or `REFUSED`. An unregistered code shows as `RCODE` followed by its decimal value. A `NOERROR` response without records of the queried type shows `NODATA` (RFC 2308).
- The outcome item's key is its title. It has no subtitle, actions or completion.

### 5.5 Record items

- The key is the record's position in the answer, in decimal. Items carry no completion.
- The title is the record data in the clean form of section 5.6.
- The subtitle joins up to three parts with ` · `. It is empty when none applies.
  1. The type, when it differs from the queried type or the owner differs from the queried name. Owner and queried name compare in ACE form, ASCII case-insensitively and ignoring a trailing dot.
  2. The owner in clean form, under the same condition as the type.
  3. The ACE title, when it differs from the title (section 5.7).
- Examples are `CNAME · www.example.com`, `10 xn--bcher-kva.example` for the title `10 bücher.example`, and `CNAME · www.bücher.example · shop.xn--bcher-kva.example`.

Actions in order, each present only for the listed types:

| Label | Kind | Types | Payload |
|---|---|---|---|
| Copy | `copy` | all | The title. |
| Copy as punycode | `copy` | all | The ACE title. Present only when it differs from the title. |
| Look up A | `set_query` | `CNAME`, `NS`, `MX`, `SRV`, `PTR` | The lookup query for type `A` and the target name in clean form. |
| Look up AAAA | `set_query` | `CNAME`, `NS`, `MX`, `SRV`, `PTR` | The lookup query for type `AAAA` and the target name in clean form. |
| Look up PTR | `set_query` | `A`, `AAAA` | The lookup query for type `PTR` and the address. |
| Copy as zone line | `copy` | all | The record as a zone file line (section 5.6). |

- A lookup query is the current query with the type and domain of section 5.1 replaced, which keeps the configured trigger text in front. A target name goes in as shown in the title, and the lookup converts it back (section 5.3).
- A target of `.`, which marks a null MX (RFC 7505) or an SRV service that is not available, gets neither "Look up A" nor "Look up AAAA".

### 5.6 Record text

Record data has two text forms: the clean form for titles and the zone form for zone lines. Both list the fields below, joined by single spaces, with integers in decimal.

| Type | Fields |
|---|---|
| `A` | Address in dotted decimal. |
| `AAAA` | Address in RFC 5952 form. |
| `CNAME`, `NS`, `PTR` | Name. |
| `MX` | Preference, exchange. |
| `SRV` | Priority, weight, port, target. |
| `SOA` | Primary name server, responsible mailbox, serial, refresh, retry, expire, minimum. |
| `CAA` | Flags, tag, value as a quoted string. |
| `TXT` | Character strings. |
| other | The RFC 3597 generic form `\# <length> <hex>`. |

- Names keep the escapes `\.` for a dot inside a label and `\\` for a backslash. The clean form drops the trailing dot, except for the root name `.`, and shows names in Unicode where section 5.7 allows. The zone form writes every name absolute, with its trailing dot, and always in ACE form as received.
- The clean form concatenates TXT strings without quotes or separators, which reassembles values split into 255-byte strings, such as DKIM keys. A `\` inside them stays literal. The zone form quotes each string, escapes `"` and `\` with a backslash and separates the strings by spaces.
- In both forms, ASCII control bytes, DEL and bytes outside valid UTF-8 become `\DDD`, the three-digit decimal byte value (RFC 1035). Valid UTF-8 stays literal. Every text therefore stays one line of valid UTF-8.
- A zone line is the owner, the TTL in seconds, `IN`, the type and the record data in zone form, joined by single spaces, such as `www.example.com. 300 IN CNAME example.net.`.
- A type without a supported name, wherever the plugin writes it, is its IANA mnemonic, or `TYPE` followed by its decimal value when it has none (RFC 3597).

### 5.7 Internationalized names

- Conversion in either direction follows UTS #46 with nontransitional processing, CheckBidi and CheckJoiners, and without the STD3 rules, which would refuse `_` labels such as `_dmarc`.
- A name in the clean form shows in Unicode when it holds a label starting with `xn--`, ASCII case-insensitively, and converts without error. A name with an escape (section 5.6) or a conversion error shows as received, in whole.
- This covers names in record data and owners in the subtitle. TXT strings and CAA values are never converted.
- The ACE title is the title with every converted name back in its received ACE form.
- Showing the ACE title in the subtitle keeps lookalike names recognizable, since Unicode titles may hide a homograph.

### 5.8 IDN conversion

The pseudo-type `IDN` converts the domain of the lookup trigger between its Unicode and ACE forms, locally and at once, without the `debounce_ms` wait.

- A domain with a non-ASCII character converts to ACE, any other domain to Unicode. Conversion follows section 5.7, applies to the domain as typed, without the escapes of section 5.6, and keeps a trailing dot.
- A conversion error reports a plugin diagnostic that states the problem and yields no items.
- Otherwise the plugin pushes one item. Its key and title are the converted domain, its subtitle is the domain as typed, or empty when that equals the title.
- Its completion is the lookup query (section 5.5) for type `IDN` and the title. Tab therefore puts the converted domain into the query, and the following conversion shows the other form again. The item carries no completion when the title equals the domain as typed, or when the query doesn't end with the type and domain.
- Its only action is a `copy` of the title. Its label is "Copy punycode" when the domain as typed holds a non-ASCII character, "Copy IDN" when the title does, and "Copy" when both are ASCII.

Example triggers: regex `dns\s+(\S+)\s+(\S+)` (lookup), regex `dns(?:\s+(\S*))?` (suggestion).

## 6. virsh

Lists, boots and shuts down libvirt domains through the libvirt C API and opens them in a viewer.

| Setting | Default | Meaning |
|---|---|---|
| `uri` | `qemu:///system` | libvirt connection URI. An empty value fails `create` with a diagnostic. |
| `viewer` | `virt-viewer` | Viewer argv prefix. An empty list or an empty first element fails `create` with a diagnostic. |
| `icon_running` | `media-playback-playing` | Image of running domains. |
| `icon_paused` | `media-playback-paused` | Image of paused domains. |
| `icon_suspended` | `system-suspend` | Image of domains suspended by guest power management. |
| `icon_crashed` | `dialog-error` | Image of crashed domains. |
| `icon_stopped` | `media-playback-stopped` | Image of inactive domains. |

- Every `icon_*` setting is an icon theme name or a path, with the rules of section 4.2.
- `dialog-error` and `system-suspend` are part of the Icon Naming Specification, the `media-playback-*` defaults are not. A theme without one leaves the host's fallback image.
- The plugin authenticates without interaction. A URI that needs credentials fails like an unreachable daemon (section 2.4).

### 6.1 States

Every defined domain is either active or inactive. An active domain shows the state libvirt reports for it.

| Domain | Subtitle state | Image |
|---|---|---|
| Active, paused | Paused | `icon_paused` |
| Active, suspended by guest power management | Suspended | `icon_suspended` |
| Active, crashed | Crashed | `icon_crashed` |
| Active, any other state | Running | `icon_running` |
| Inactive | Stopped | `icon_stopped` |

- libvirt reports no booting state, and a shutdown request leaves the domain running until the guest powers off. The plugin shows neither.

### 6.2 Queries and items

- A query lists all defined domains. Active domains come first, each group ordered bytewise by title, ties bytewise by name.
- Capture 1 filters (section 2.1) over the title and the name. Without a filter, all domains are shown.
- The layout is `list`, and items carry no completion.
- The key is the domain name. The title is the domain's title metadata when it is present and non-empty, otherwise the name.
- The subtitle is the state from section 6.1, then `autostart` when the domain starts with the host, then the IP address of an active domain when it has one, joined by ` · `, such as `Running · autostart · 192.168.122.14`.
- The IP address comes from the DHCP leases of libvirt's own networks, never from a guest agent. It is the first IPv4 address over the domain's interfaces in definition order, otherwise the first IPv6 address. A domain on a network that libvirt doesn't serve has none.

### 6.3 Actions

Actions in order, each present only in the listed groups:

| Label | Kind | Groups | Effect |
|---|---|---|---|
| Open in virt-viewer | `spawn` | all | `viewer` plus `--connect <uri> --attach <name>`. |
| Boot | `invoke` | Stopped | Starts the domain. |
| Send shutdown request | `invoke` | Running | Requests a guest shutdown. |
| Send reboot request | `invoke` | Running | Requests a guest reboot. |
| Copy IP address | `copy` | active | The IP address of section 6.2. Present only when the domain has one. |
| Copy name | `copy` | all | The domain name. |
| Copy UUID | `copy` | all | The domain UUID in lowercase 8-4-4-4-12 form. |
| Force off | `invoke` | active | Stops the domain immediately, like pulling the power cord. |

- The viewer of an inactive domain opens empty. Opening the viewer never boots the domain.
- Paused, suspended and crashed domains get no shutdown request and no reboot, since their guest can't act on them.
- Send shutdown request and Send reboot request never force anything. Force off is last. It is never the default action.
- A successful `invoke` returns "keep shown", and the re-run query shows the resulting state. A failure, such as a domain that no longer exists or changed state meanwhile, reports a plugin diagnostic that states the problem and returns "keep results". The cause is logged.

Example trigger: regex `virsh(?:\s+(.*))?`.

## 7. pass

Reads credentials from exactly one Secret Service collection on the session bus (`org.freedesktop.secrets`).

| Setting | Default | Meaning |
|---|---|---|
| `collection` | required | Collection label, or a D-Bus object path when the value starts with `/`. |
| `username_attributes` | `[UserName, username, user]` | Attribute names tried in order for the username. |
| `username_skip_label_name` | `false` | Pass over a username value equal to the label's name (section 7.1). |
| `icon` | `password-copy` | Image of every item, an icon theme name or a path, as in section 4.2. |

- Only the configured collection is ever accessed.
- `username_attributes` is a list of strings. An empty list or an empty name fails `create` with a diagnostic.

### 7.1 Items

- A query lists the collection's items without retrieving any secret. The layout is `list`, and items carry no completion.
- The key is the item's D-Bus object path, which the service keeps unique.
- The title is the item's `Path` attribute without its leading `/` when that is non-empty, such as `nas/samba`. KeePassXC exposes this attribute, relative to its exposed group. Otherwise the title is the item label, shown verbatim, which already carries a folder path with services that render folders into it, such as KWallet. An item without either shows its object path, since an item needs a title.
- The username is the value of the first attribute in `username_attributes` that is present with a non-empty value. Without one, the item has no username.
- With `username_skip_label_name`, a value equal to the label's name counts as absent, and the next attribute is tried. The label's name is the text after its last `/`, or the whole label without one. The comparison is bytewise and uses the label even where the title comes from `Path`. KWallet has no username and fills username attributes with the label's name, which would otherwise repeat the title.
- The subtitle is the username, or empty.
- Every item has the same image from `icon`, with the rules of section 4.2: a value containing `/` is a path setting (section 2.2) and becomes a `file` image, any other value an `icon` image, and an empty value fails `create` with a diagnostic.
- The default `password-copy` is not part of the Icon Naming Specification. A theme without it leaves the host's fallback image.
- The order is bytewise by title. Capture 1 filters (section 2.1) over the title and the username.

### 7.2 Actions

| Label | Kind | Effect |
|---|---|---|
| Copy secret | `invoke` | Fetches the secret and hands over a follow-up `copy` with `sensitive` set (0001 sections 6.3 and 10.6). |
| Copy username | `copy` | The username. Present only when the item has one. |

- The secret is fetched only on activation, never during a query. The plugin keeps no copy of it after `invoke` returns.
- If the item is locked, "Copy secret" requests an unlock and waits for the service's prompt to complete. A dismissed prompt returns "hide" without a follow-up.
- A failed retrieval, such as a lost service, a failed unlock, an item that no longer exists or a secret that is not valid UTF-8, reports a plugin diagnostic that states the problem and returns "keep results", which shows it (0001 section 10.6). The cause is logged.

### 7.3 Locked collection

- While the collection is locked, a query lists a single item instead of the collection's items. Its title asks to unlock the collection by its label, and its only action, "Unlock", is an `invoke`.
- "Unlock" requests an unlock and waits for the service's prompt to complete. On success it returns "keep shown", and the re-run query lists the items. A dismissed prompt returns "keep results". A failure reports a plugin diagnostic and returns "keep results".
- A query never requests an unlock itself, which keeps prompts from opening while typing.

### 7.4 Errors

- An unreachable service follows section 2.4.
- A label that matches no collection or several collections, and a path that names no collection, report a plugin diagnostic that states the problem.
- The transport encryption of the session is whatever the plugin and the service negotiate, an encrypted algorithm preferred and `plain` accepted.

Example trigger: regex `pass(?:\s+(.*))?`.

## 8. calc

Evaluates the whole query as an arithmetic expression, without a prefix, and converts the result between units of a fixed set.

| Setting | Default | Meaning |
|---|---|---|
| `help_prefix` | none | Query prefix that lists the functions and constants instead of evaluating (section 8.9). |

- An empty `help_prefix` fails `create`, since it would make every query a help query.

### 8.1 Syntax

- Numbers are decimal with an optional fraction after `.` and an optional exponent (`2.5`, `.5`, `1e-3`). The decimal separator never depends on the locale. An `e` directly after a number starts an exponent only when a digit, or a sign and a digit, follows. `5eV` is therefore `5` followed by the unit `eV`.
- Integer literals in other bases start with `0x` (hexadecimal), `0o` (octal) or `0b` (binary), such as `0xff`. The prefix is lowercase, hexadecimal digits match ASCII case-insensitively.
- Operators, from lowest to highest precedence, are `+ -`, `* /`, unary `-` and `^`. `^` is right-associative and binds tighter than unary minus, so `-2^2` is `-4`. Parentheses group, and whitespace is ignored.
- Functions take one parenthesized argument: `sqrt`, `cbrt`, `abs`, `exp`, `ln`, `log` (base 10), `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `floor`, `ceil` and `round`. Angles are in radians. The constants are `pi` and `e`. Names are lowercase and match exactly.
- The expression ends where a complete operand is followed by a letter or `°` instead of an operator. The rest of the query is its unit part (section 8.5). Since implicit multiplication doesn't exist, a trailing name can only be a unit.
- A query that is not a complete expression, such as `3+` or `sqrt(`, yields no items. This keeps the section absent while the user is typing. An error in an already complete part, as in `1/0 +`, stays unreported until the whole query is complete.
- Nesting deeper than 200 levels of parentheses, function arguments, unary minus and exponents is no complete expression.

### 8.2 Values

No result depends on hardware floating point. Every value is either exact or approximate.

- An exact value is a rational number of unbounded precision. Number literals are read exactly, so `0.1+0.2` is `0.3`.
- `+`, `-`, `*`, `/`, `abs`, `floor`, `ceil`, `round` and `^` with an integer exponent keep exact operands exact. `round` rounds halves away from zero. `0^0` is `1`.
- `sqrt` and `cbrt` of an exact value are exact when the root is rational, such as `sqrt(9/4)`, and approximate otherwise.
- `pi`, `e`, the other functions and `^` with a non-integer exponent yield approximate values, as does any operation with an approximate operand.
- An approximate value is a binary floating-point number with a 256-bit significand. Each operation is correctly rounded to nearest, an exact operand is first rounded the same way. Errors accumulate across operations, so `sin(pi)` gives a tiny nonzero value instead of `0`.
- An exact value whose numerator or denominator would exceed 100 000 decimal digits is computed approximately instead. This covers literals such as `1e999999` and powers such as `3^1000000`.
- A final exact value whose exact text (section 8.4) would exceed 10 000 characters is shown approximately too, which keeps titles and completions within the item limits.

### 8.3 Errors

A complete expression without a finite real result reports a plugin diagnostic that describes the problem and yields no items. This covers division by zero, `0` raised to a negative power, a negative base with a non-integer exponent, `sqrt`, `ln` or `log` outside their domains, `asin` or `acos` outside `[-1, 1]`, and an approximate value whose magnitude exceeds the floating-point exponent range.

### 8.4 Result item

A query without a unit part pushes one item, unless the title would repeat the query with surrounding whitespace removed and the subtitle shows no approximation. A lone number such as `42` or `-5` then yields nothing, while `1e3`, `0xff` or `pi` still show their value. The item's first action, "Copy", is a `copy` of the title. When the subtitle shows the decimal approximation, a second action "Copy approximation" copies it without the `≈ ` mark.

| Result | Title | Subtitle |
|---|---|---|
| Exact, finite decimal expansion | The exact decimal, such as `0.3` or `-12.125`. | The query. |
| Exact, infinite decimal expansion | The reduced fraction, such as `2/3` or `-1/7`. | `≈ ` followed by the decimal approximation. |
| Approximate | The decimal approximation. | The query. |

- Exact decimals are positional, without trailing zeros and without a `.` for integers.
- A decimal approximation is correctly rounded to 50 significant digits, and trailing zeros are removed. It is positional when its magnitude is at least `1e-10` and below `1e50`, otherwise a mantissa with one digit before the `.`, then `e` and the decimal exponent, such as `6.02214076e23`.
- The completion is the title, wrapped in parentheses when it is a fraction or negative. Tab followed by more input then chains calculations without precedence surprises: `2/3` completes to `(2/3)`, and a following `^2` squares the whole fraction. Chaining after an approximation continues from its decimal text, read exactly.

### 8.5 Unit conversion

The unit part takes one of three forms. Runs of whitespace inside it count as one space, and `to` counts only as a whole word.

| Form | Example | Items |
|---|---|---|
| `<source>` | `5 km` | One per other unit of the source's kind, in table order (section 8.6). |
| `<source> to <target>` | `5 km to mi` | One for the target. |
| `to <base>` | `255 to hex` | One for the base (section 8.7). |

- Units match the symbols and aliases of section 8.6 exactly, case included.
- A source or target that is no unit of the set yields no items, since it may be a unit still being typed.
- A source and target of different kinds, a base target after a source unit, and a unit target without a source report a plugin diagnostic and yield no items.
- The expression's value is taken in the source unit and converted through the kind's base unit. Conversion keeps exact values exact, apart from `rad`, which goes through `pi`.
- Temperatures are absolute, never differences. `10 C to F` is `50`.

A conversion item's title is the converted value, a space and the symbol, such as `0.3048 m` for `1 ft`.

- The value is the exact decimal when its expansion is finite, otherwise the decimal approximation of section 8.4. A fraction never appears in the title, since conversion factors make most fractions unreadable.
- The subtitle is the unit's name from section 8.6, preceded by `≈ ` when the title's value is rounded.
- The key is the target symbol. The layout is `list`.
- The completion is the exact value in the completion form of section 8.4, a space and the symbol, such as `(78125/25146) mi`. Chaining from a conversion therefore stays exact.
- The actions are "Copy", a `copy` of the value, and "Copy with unit", a `copy` of the whole title.

### 8.6 Units

Each kind's first unit is its base. Values are exact definitions in that base. Names are translated texts (section 2.3).

| Kind | Symbol (aliases) | Name | Value |
|---|---|---|---|
| Length | `m` | meter | 1 |
| | `mm` | millimeter | 0.001 |
| | `cm` | centimeter | 0.01 |
| | `km` | kilometer | 1000 |
| | `in` | inch | 0.0254 |
| | `ft` | foot | 0.3048 |
| | `yd` | yard | 0.9144 |
| | `mi` | mile | 1609.344 |
| | `nmi` | nautical mile | 1852 |
| Mass | `kg` | kilogram | 1 |
| | `mg` | milligram | 0.000001 |
| | `g` | gram | 0.001 |
| | `t` | tonne (metric) | 1000 |
| | `oz` | ounce | 0.028349523125 |
| | `lb` | pound | 0.45359237 |
| | `st` | stone | 6.35029318 |
| Temperature | `K` | kelvin | x |
| | `C` (`degC`, `°C`) | degree Celsius | x + 273.15 |
| | `F` (`degF`, `°F`) | degree Fahrenheit | (x + 459.67) × 5/9 |
| Volume | `l` (`L`) | liter | 1 |
| | `ml` (`mL`) | milliliter | 0.001 |
| | `m^3` | cubic meter | 1000 |
| | `gal` | US gallon | 3.785411784 |
| | `imp gal` | imperial gallon | 4.54609 |
| | `fl oz` | US fluid ounce | 0.0295735295625 |
| | `cup` | US cup | 0.2365882365 |
| | `tbsp` | tablespoon | 0.01478676478125 |
| | `tsp` | teaspoon | 0.00492892159375 |
| Area | `m^2` | square meter | 1 |
| | `km^2` | square kilometer | 1000000 |
| | `ha` | hectare | 10000 |
| | `acre` | acre | 4046.8564224 |
| | `ft^2` | square foot | 0.09290304 |
| | `mi^2` | square mile | 2589988.110336 |
| Speed | `m/s` | meter per second | 1 |
| | `km/h` | kilometer per hour | 5/18 |
| | `mph` | mile per hour | 0.44704 |
| | `kn` | knot | 463/900 |
| Data size | `B` | byte | 1 |
| | `bit` | bit | 1/8 |
| | `kB` | kilobyte | 1000 |
| | `MB` | megabyte | 10^6 |
| | `GB` | gigabyte | 10^9 |
| | `TB` | terabyte | 10^12 |
| | `KiB` | kibibyte | 2^10 |
| | `MiB` | mebibyte | 2^20 |
| | `GiB` | gibibyte | 2^30 |
| | `TiB` | tebibyte | 2^40 |
| Duration | `s` | second | 1 |
| | `ms` | millisecond | 0.001 |
| | `min` | minute | 60 |
| | `h` | hour | 3600 |
| | `d` | day | 86400 |
| | `wk` | week | 604800 |
| Energy | `J` | joule | 1 |
| | `kJ` | kilojoule | 1000 |
| | `cal` | calorie | 4.184 |
| | `kcal` | kilocalorie | 4184 |
| | `Wh` | watt-hour | 3600 |
| | `kWh` | kilowatt-hour | 3600000 |
| | `eV` | electronvolt | 1.602176634e-19 |
| | `BTU` | British thermal unit | 1055.05585262 |
| Power | `W` | watt | 1 |
| | `kW` | kilowatt | 1000 |
| | `hp` | horsepower | 745.69987158227022 |
| Pressure | `Pa` | pascal | 1 |
| | `kPa` | kilopascal | 1000 |
| | `bar` | bar | 100000 |
| | `atm` | standard atmosphere | 101325 |
| | `psi` | pound per square inch | 0.45359237 × 9.80665 / 0.0254^2 |
| | `mmHg` | millimeter of mercury | 133.322387415 |
| Angle | `deg` | degree | 1 |
| | `rad` | radian | 180/pi |
| | `grad` | gradian | 0.9 |
| | `turn` | turn | 360 |

- In the temperature rows, x is the value in that unit, and the expression gives kelvin.
- `cal` is the thermochemical calorie, `BTU` the International Table one and `hp` mechanical horsepower. `cup` is 8 US fluid ounces, `tbsp` half and `tsp` a sixth of one.

### 8.7 Bases

The base targets are `hex`, `oct`, `bin` and `dec`.

- The value must be an exact integer. Anything else reports a plugin diagnostic and yields no items.
- The title is the integer in that base with its literal prefix and lowercase digits, such as `0xff` or `-0b101`. `dec` gives the plain decimal integer.
- The subtitle is the base's name (hexadecimal, octal, binary, decimal). The completion follows section 8.4, and the only action is `copy` of the title.

### 8.8 Placement

Enter and Tab act on the selected item, which starts on the first non-empty section (0001 section 7.5). The instance belongs above any instance with an `any` trigger in the configuration.

### 8.9 Help items

- A query starting with `help_prefix`, compared byte-exact, shows help items instead of being evaluated. The rest of the query is the filter (section 2.1), matched against the name and the description.
- One item per function of section 8.1 in its order, then `pi` and `e`, up to the item cap.
- A function's title is its name followed by `(x)`, a constant's title its name. The subtitle is a translated description. The key is the name.
- A function completes to its name and `(`, a constant to its name. Help items have no actions.
- The instance needs a trigger that routes the prefix to it, since the expression trigger requires a digit.

Example triggers: regex `(?=.*\d)[\d\s.+\-*/^()a-zA-Z]+`, and prefix `?calc` with `help_prefix` set to `?calc`.

## 9. unicode

Looks up Unicode code points by their `U+` notation or by the characters themselves, or searches them by name.

| Setting | Default | Meaning |
|---|---|---|
| `mode` | `notation` | `notation` reads capture 1 as hexadecimal digits, `name` as a filter over names, `character` as the characters to look up. Any other value fails `create`. |

- Every item has layout `list`. Its key and subtitle are the normalized notation: `U+`, then the value in uppercase hex padded to at least four digits. Title, image and actions follow sections 9.4 to 9.6.
- Name data comes from the Unicode version the system provides, which the plugin does not pin.

### 9.1 Notation mode

- Capture 1 holds the hexadecimal digits, matched ASCII case-insensitively. Up to six digits are accepted, leading zeros included.
- A capture that is empty yields no items, which keeps the section absent while `U+` is being typed. A capture with a non-hex character, more than six digits or a value above `10FFFF` reports a plugin diagnostic and yields no items.
- Otherwise the plugin pushes one item for the code point.

### 9.2 Name mode

- Capture 1 filters (section 2.1) over a single field: the code point's Name property, or for a code point without one, its control alias from section 9.4. Code points with neither, which carry only a code point label, never match.
- A filter without terms yields no items, unlike section 2.1, since listing code points from `U+0020` on helps nobody.
- Matching items are sorted by the counts of the `filter rank` service (0001 section 10.3): whole words, then word prefixes, both highest first, then by ascending code point.
- The item cap applies after sorting.
- The search stops early once the generation is canceled, and a canceled search pushes nothing.

### 9.3 Character mode

- Capture 1 is taken verbatim, without trimming. Whitespace is looked up like any other character, which keeps `U+0020`, `U+00A0` and `U+3000` reachable.
- An empty or unset capture yields no items.
- Every code point of the capture yields one item, in input order. A code point that already yielded an item in the same query yields none again, since keys are unique within a generation.
- Items stop at the item cap.
- A sequence of several code points, such as an emoji ZWJ sequence, a flag or a combining sequence, is listed as its code points, without a name for the whole sequence.

### 9.4 Title

The title is the first of these that exists:

1. The code point's Name property, which includes the algorithmic names of CJK unified ideographs and Hangul syllables.
2. Its first alias of type `control` in `NameAliases.txt`, such as `CHARACTER TABULATION` for `U+0009`.
3. Its code point label from the Unicode Standard: `<control-0080>`, `<private-use-E000>`, `<surrogate-D800>`, `<noncharacter-FDD0>` or `<reserved-0378>`.

### 9.5 Image

- A code point is printable when its general category is a letter, mark, number, punctuation or symbol (`L*`, `M*`, `N*`, `P*`, `S*`).
- A printable code point gets a `text` image (0001 section 6.2) of the character itself. A combining mark (`M*`) is drawn on `U+25CC DOTTED CIRCLE`, since it has no base to attach to otherwise.
- Every other code point gets no image and shows the fallback.

### 9.6 Actions

| Label | Kind | Payload |
|---|---|---|
| Copy character | `copy` | The code point encoded as UTF-8, without the dotted circle. |
| Copy name | `copy` | The notation, a space and the title, such as `U+0041 LATIN CAPITAL LETTER A`. |

- Surrogates have no UTF-8 encoding, and `U+0000` would end the text for most clipboard readers. Neither gets "Copy character", which leaves "Copy name" as the default.

Example triggers: regex `(?i)u\+([0-9a-f]*)(?:\s.*)?` with completion `U+` for notation mode, prefix `uc ` for a second instance in name mode, prefix `ch ` for a third in character mode.

## 10. desktop-entries

Lists the applications described by XDG desktop entry files in configured directories and starts them.

| Setting | Default | Meaning |
|---|---|---|
| `directories` | required | Directories holding `*.desktop` files, in precedence order. |
| `launcher` | none | Launcher argv, one slot per list entry, that starts an entry from its file path instead of its `Exec` (section 10.7). |
| `terminal` | none | Terminal argv, one slot per list entry, that runs the commands of `Terminal=true` entries (section 10.8). Without it, those entries are skipped. |

- Only the configured directories are read. The XDG data directories and other system locations are never consulted.
- Without `launcher`, entries are started by spawning their command lines directly. `xdg-open` is never involved.

### 10.1 Directories

- Each directory contributes every name directly inside it that ends in `.desktop` and resolves to a regular file. Symbolic links are followed, both for these names and for the configured directories themselves. Subdirectories are not entered.
- When several directories hold a file of the same name, the first directory in `directories` wins and the others are ignored.
- An entry's path is the absolute path of its directory joined with its file name. Symbolic links in it stay unresolved.
- The directories are read on the first query and kept for the instance's lifetime. A reload therefore rereads them. A missing or unreadable directory reports a plugin diagnostic while the other directories' entries are still listed, and the next query reads all directories again.

### 10.2 Entry files

Files follow the Desktop Entry Specification's basic format, with these rules:

- A file that is not valid UTF-8, holds a line that is neither blank, a comment, a group header nor a key-value pair, or repeats a key within a group is skipped and logged.
- Only the `[Desktop Entry]` group and the `[Desktop Action <id>]` groups are read. Keys that this section doesn't use, such as `NoDisplay`, `OnlyShowIn` or `TryExec`, are ignored.
- String values undo the escapes `\s`, `\n`, `\t`, `\r` and `\\`.
- An entry is listed when `Type` is `Application` and `Name` and `Exec` are present. `Hidden=true` skips it silently, and so does `Terminal=true` while `terminal` is unset. Any other skipped entry is logged.
- A localized key such as `Name` or `GenericName` is looked up through the instance's preferred languages ([`0003-i18n.md`](0003-i18n.md) section 2). A tag with a region tries `Name[ll_CC]`, then `Name[ll]`, a tag without one only `Name[ll]`, and the next language follows. A script subtag is ignored, since desktop entry locales carry none. Without a match, the unlocalized key applies. Keys carrying an `@modifier` or an encoding suffix never match.

### 10.3 Queries and items

- Capture 1 filters per section 2.1 over two fields: the unlocalized `Name`, and the single `Name[...]` value that the localized lookup of section 10.2 selects, if any. No other `Name[...]` value, no other key and not the file name is searched.
- The layout is `list`. Items are ordered bytewise by title.
- The key is the file name. The title is the localized `Name`, and the subtitle is the localized `GenericName`, if any.
- Items carry no completion.

### 10.4 Icon

- The value goes through the host's `expand path` service (0001 section 10.3). A result that starts with `/` becomes a `file` image.
- A value without `/` becomes an `icon` image, a theme icon name.
- An empty or missing `Icon` becomes the `icon` image `application-x-executable`, the Icon Naming Specification's name for executables. A relative path does the same and is logged.
- A theme without `application-x-executable` leaves the host's fallback image.

### 10.5 Actions

- The first action is "Launch", a `spawn` of the entry's `Exec`, or of the launcher argv when `launcher` is set (section 10.7). Without `launcher`, an invalid `Exec` skips the entry and is logged. With it, the entry's own `Exec` only has to be present.
- Every identifier in the entry's `Actions` list, in list order, adds a `spawn` action from the group `[Desktop Action <id>]`. Its label is that group's localized `Name`, and its argv comes from that group's `Exec`.
- An action whose group is missing, lacks `Name` or `Exec`, or has an invalid `Exec` is left out and logged. The entry stays listed. Identifiers beyond the action limit (0001 section 10.8), less the slot of "Copy command", are left out and logged.
- The last action is "Copy command", a `copy` of the argv that "Launch" spawns, as a command line under the rules of section 4.3. When "Launch" has a `cwd`, the command line is preceded by `cd -- `, the `cwd` quoted under the same rules, and ` && `, which makes a pasted command run where the spawn would.
- `Path`, after `~` expansion as in section 10.4, becomes the `cwd` of every action that spawns an `Exec`. An empty or missing `Path` leaves `cwd` unset. A relative `Path` leaves out those actions and is logged. Without `launcher`, the entry is then skipped.
- For a `Terminal=true` entry, every action that spawns an `Exec` spawns the terminal argv built from it instead (section 10.8), with the same `cwd`. The "Launch" action of `launcher` stays as it is, since the launcher reads `Terminal` itself.

### 10.6 Command lines

An `Exec` value turns into argv after the string escapes of section 10.2. The quoting rules are a superset of the Desktop Entry Specification's `Exec` key rules: they add the POSIX shell word quoting that GLib and LXQt accept, without any shell expansion. Every conforming value gives the same argv as under the specification.

- Arguments are separated by one or more unquoted spaces, tabs or newlines. Leading and trailing ones are ignored.
- An argument is a sequence of unquoted text, double-quoted spans and single-quoted spans, joined without a separator. `WINEPREFIX="/home/u/.wine"` is one argument, `WINEPREFIX=/home/u/.wine`. A quoted span may be empty, and `""` alone is an empty argument.
- Inside double quotes, `\"`, `` \` ``, `\$` and `\\` stand for the escaped character. A backslash before any other character stays literal together with that character.
- Inside single quotes, every character up to the next `'` is literal, including `\` and `"`. A single-quoted span can't contain `'`.
- Outside quotes, a backslash makes the next character literal, including a space, a quote or another backslash.
- A missing closing quote or a backslash at the end of the value makes the command line invalid.
- Reserved characters such as `~`, `$`, `|`, `;`, `*` or `#` stay literal, quoted or not, since no shell ever interprets the result.

| `Exec` line in the file | argv |
|---|---|
| `sh -c 'a; b'` | `sh`, `-c`, `a; b` |
| `sh -c "echo \\"x\\""` | `sh`, `-c`, `echo "x"` |
| `env WINEPREFIX="/home/u/.wine" wine C:\\\\a\\\\b.lnk` | `env`, `WINEPREFIX=/home/u/.wine`, `wine`, `C:\a\b.lnk` |
| `prog a\\ b ""` | `prog`, `a b`, the empty argument |

- Field codes are expanded in each argument after unquoting, once, without rescanning the replacement. Quoting doesn't protect `%`. A literal `%` is always written `%%`:

| Code | Expansion |
|---|---|
| `%%` | `%` |
| `%f`, `%F`, `%u`, `%U` | Removed, since no files or URLs are passed. |
| `%i` | The arguments `--icon` and the raw `Icon` value, or nothing when `Icon` is empty or missing. Valid only as an argument on its own. |
| `%c` | The item title. |
| `%k` | The entry's path (section 10.1). |
| `%d`, `%D`, `%n`, `%N`, `%v`, `%m` | Removed, as the specification deprecates them. |

- An argument that consisted only of removed field codes is dropped. Replacements never split into several arguments.
- Any other `%` sequence, a trailing `%`, more than one of `%f`, `%F`, `%u` and `%U`, or an empty program after expansion makes the command line invalid.

### 10.7 Launcher

`launcher` hands the "Launch" action of every entry to an external launcher, which then interprets the file itself. Desktop actions keep spawning their own `Exec`, since launchers can't select one.

- The setting is a list of strings, one argv slot per list entry. Its first slot is the program and goes through the host's `expand path` service. The other slots stay literal.
- A slot other than the first may contain the placeholder `{desktop}`, alone or inside other text, such as `--file={desktop}`. Every occurrence in that slot is replaced with the entry's path (section 10.1), once, without rescanning. Without a placeholder, the entry's path is appended as the last argument.
- Other braces are literal. No escape exists. `{desktop}` always stands for the path.
- An empty list, an empty first slot, `{desktop}` in the first slot, or `{desktop}` in more than one slot fails `create` with a diagnostic.
- The launcher's `spawn` has no `cwd`, since the launcher reads `Path` itself.
- Listing doesn't change with `launcher`. `Hidden=true` entries stay skipped, and `Terminal=true` entries follow section 10.8.

Example settings: `launcher: ["gio", "launch", "{desktop}"]`, or `launcher: ["dex"]` with the path appended.

### 10.8 Terminal

`terminal` runs the commands of `Terminal=true` entries inside a terminal emulator. The plugin never guesses one: without the setting, those entries are skipped silently, `launcher` or not.

- The setting is a list of strings, one argv slot per list entry. Its first slot is the program and goes through the host's `expand path` service. The other slots stay literal.
- A slot other than the first may be exactly `{argv}`. That slot is replaced by the whole argv of the command line (section 10.6), one slot per argument, without rescanning. Without a placeholder, that argv is appended after the last slot.
- `{argv}` inside other text, such as `--cmd={argv}`, has no meaning, since an argv has no single-string form. Other braces are literal, and no escape exists.
- An empty list, an empty first slot, `{argv}` in the first slot, more than one `{argv}` slot, or `{argv}` inside other text fails `create` with a diagnostic.
- The terminal argv applies to "Launch" without `launcher` and to every desktop action of the entry. The `spawn` keeps the entry's `cwd` (section 10.5), which the terminal passes on to the command.
- An invalid `Exec` follows section 10.5 as without a terminal.

Example settings: `terminal: ["foot"]` or `terminal: ["alacritty", "-e"]` with the command appended, or `terminal: ["kitty", "--hold", "{argv}"]`.

Example trigger: regex `\.(.*)`. The query `.` lists every entry, and `.fire` filters by capture 1.

## 11. status-codes

Lists the status codes of one protocol from a static built-in table. An instance serves exactly one protocol.

| Setting | Default | Meaning |
|---|---|---|
| `protocol` | required | `http` or `smtp`, the table the instance lists. A missing or other value fails `create`. |

- The `http` table holds every permanent entry of the IANA HTTP Status Code Registry, named as registered. Entries marked `(Unused)` (306, 418) and temporary registrations are left out. 510 is listed as `Not Extended`, without the registry's obsolescence remark.
- The `smtp` table holds the reply codes of RFC 5321 section 4.2.3 and the 521 and 556 codes of RFC 7504, with their texts as given there. The leading `<domain>` of 220, 221 and 421 and the parenthesized remarks are left out, such as `550 Requested action not taken: mailbox unavailable`.
- Capture 1, without leading and trailing ASCII whitespace, is the filter. When it is non-empty and consists only of ASCII digits, an entry matches when its code starts with it. Otherwise the filter (section 2.1) runs over the name alone, and an empty filter lists every entry.
- Items appear in ascending code order. The layout is `list`.
- The key and title are the three-digit code, the subtitle is the name. Items carry no image and no completion.
- The only action, "Copy", is a `copy` of the code, a space and the name, such as `404 Not Found`.

Example triggers: prefix `http ` for an `http` instance, prefix `smtp ` for an `smtp` instance.

## 12. uuid

Generates one UUID (RFC 9562) of the version given as argument. The plugin has no settings.

- Capture 1, without leading and trailing ASCII whitespace, is the argument. `7` and `4` select the version, there is no default. Any other non-empty argument yields no items.
- An empty or unset argument suggests the versions in the order `7`, `4`. A suggestion's title is `UUIDv7` or `UUIDv4`, its completion is the query without trailing whitespace, a space and the version, such as `uuidgen 7`. Suggestions have no subtitle and no actions.
- Version 7 starts with the current Unix time in milliseconds in its 48 most significant bits, followed by the version, 12 random bits, the variant bits `10` and 62 random bits. Version 4 is random apart from the version and variant bits. Random bits come from the system's nondeterministic source.
- A UUID item's title is the UUID in lowercase 8-4-4-4-12 form, such as `019b1a2c-3d4e-7f01-8a2b-3c4d5e6f7a8b`. It has no subtitle and no image, and its only action, "Copy", is a `copy` of the title.
- A UUID item's completion is the current query unchanged. Tab therefore re-runs the query (0001 section 7.4), which shows a new UUID.
- The layout is `list`.

Example trigger: regex `uuidgen(?:\s+(.*))?` with the help completion `uuidgen`.

## 13. Rejected alternatives

- A separate `video-random` plugin was rejected because it duplicated the library scan, filter and actions of `mpv`.
- A single random pick per activation was rejected because a grid of picks offers a choice, and Tab draws again.
- Seek and volume controls were rejected because mpv's own key bindings cover them once its window is up.
- Several library roots were rejected because relative paths would stop being unique keys and unambiguous subtitles.
- A built-in extension list was rejected because which containers count as videos is the user's call.
- Running the `ffmpegthumbnailer` CLI was rejected for the same reason as the `virsh` CLI: helper processes started from a multithreaded host.
- Content-derived thumbnail names were rejected because computing them requires reading the video, which a stable path-derived name avoids.
- Encoding connections as `name = command line` strings in settings was rejected because it needs a quoting mini-syntax.
- Nested mappings in instance settings were rejected because a separate file keeps the host schema flat.
- A free-form connection description was rejected because user and host already identify the target.
- A suffix match on `argv[0]` was rejected because it refuses the `3`-suffixed FreeRDP 3 binaries and accepts unrelated names that end in a client name.
- Masking `/p:` in the copied command was rejected because the connection file stores it in plain text anyway, and a masked command no longer runs when pasted.
- Describing `NXDOMAIN`, `SERVFAIL` and other response codes in prose was rejected because the codes are what DNS tools print and what users search for.
- Presentation format in `dns` titles was rejected because quotes and split strings break pasted TXT values. The zone line action keeps the exact form available.
- Copying punycode by default in `dns` was rejected because "Copy" copies the title in every plugin. "Copy as punycode" covers configurations that refuse Unicode.
- A second Unicode library such as libidn2 for `dns` was rejected because ICU already serves `unicode` and `mpv`.
- Appending resolver search domains in `dns` was rejected because the answer would then depend on the network the machine is attached to.
- Driving libvirt through the `virsh` CLI was rejected because it means parsing output and starting helper processes from a multithreaded host.
- A booting state in `virsh` was rejected because libvirt reports a started domain as running right away, and only a guest agent could tell when the boot finishes.
- A shutting-down state in `virsh` was rejected because libvirt keeps a domain running after a shutdown request, and tracking the plugin's own requests misses those from other clients and the guest.
- An autostart toggle in `virsh` was rejected in favor of showing the flag in the subtitle.
- Fetching secrets at query time was rejected because it keeps secrets in memory on every keystroke.
- Skipping a username equal to the label's name by default was rejected because a real username can equal an entry's name, which only the user can rule out.
- The DH Secret Service session was rejected because it adds a crypto dependency to protect a bus that only the user's own processes can read.
- Implicit multiplication in `calc` (`2pi`) was rejected because it makes `2e5` ambiguous between an exponent and a product with `e`.
- Hardware binary floating point in `calc` was rejected because base 2 fractions can't represent most decimal inputs, so results like `0.1+0.2` come out wrong.
- libqalculate for `calc` was rejected because it wraps the same arbitrary-precision libraries, pulls in libxml2 and brings optional network features that are unwanted here.
- Limiting `calc` to exact operations was rejected because it drops roots, logarithms, trigonometry and the constants.
- Showing non-terminating `calc` results only as rounded decimals was rejected because Tab chaining would continue from the rounded value.
- A separate unit conversion plugin was rejected because it needs the `calc` parser, values and formatting, which would have to move into a shared library first.
- Arithmetic on units (`3 m * 2 m`) was rejected because dimensional analysis needs a unit algebra, while one unit on the whole result covers conversion.
- `in` as a conversion keyword was rejected because it is also the inch symbol.
- Currency was rejected because exchange rates need the network.
- `KB` was rejected because it means 1000 or 1024 bytes depending on the source. Months and years were rejected because their lengths vary.
- A name table generated into `unicode` at build time was rejected because the system's Unicode library already carries the data, and a pinned copy needs a generator and its own updates.
- Telling `unicode` name searches from notation by the capture alone was rejected because a filter such as `face` is valid hex.
- Searching code point labels in `unicode` name mode was rejected because a label only states a kind and the notation, which describes no particular character.
- The character as the `unicode` subtitle was rejected because a `text` image shows it at icon size, where small marks and punctuation stay readable.
- Looking up only the first code point in `unicode` character mode was rejected because a pasted sequence would silently hide its modifiers and joiners.
- Grouping `unicode` character mode items per grapheme cluster was rejected because items have no grouping inside a section.
- Names for named sequences and emoji sequences in `unicode` were rejected because ICU4C carries no such data, and a pinned table needs a generator and its own updates.
- Trimming spaces in `unicode` character mode was rejected because `U+0020` would become unreachable.
- A `.<file name>` completion for desktop entries was rejected because the filter reads only `Name` values, which the file name need not match.
- Launching desktop entries through `xdg-open` was rejected because it opens a file by its MIME type, which many desktops map to a text editor rather than the application.
- A launcher by default was rejected because what starts would then depend on the desktop environment, and desktop actions would still need the plugin's own `Exec` handling.
- Detecting the terminal for `Terminal=true` entries from the desktop environment, `$TERMINAL` or `xdg-terminal-exec` was rejected because every desktop answers differently, while a configured argv states the user's choice exactly.
- Running `Exec` through `sh -c` was rejected because a missing program can then no longer be detected before spawning, and field code replacements would need shell quoting.
- The Desktop Entry Specification's strict quoting was rejected because it refuses Wine entries and single-quoted `sh -c` scripts, which GLib and LXQt start.
- Expanding `~` and environment variables in `Exec` arguments, as LXQt does for a fixed set of names, was rejected because GLib doesn't, so entries relying on it fail on GNOME anyway.
- Listing `418 I'm a teapot` in the `status-codes` HTTP table was rejected because HTTP only reserves the code against reuse and defines no meaning for it.
- Several protocols per `status-codes` instance were rejected because codes such as 250 or 550 mean different things in HTTP and SMTP, and a mixed list needs a protocol marker on every item.
- A default `protocol` was rejected because an instance would then list HTTP codes behind any trigger without saying so in its configuration.
- SMTP enhanced status codes (RFC 3463) were rejected because their `class.subject.detail` form needs its own filter rule, while the three-digit reply codes share the HTTP rules unchanged.
