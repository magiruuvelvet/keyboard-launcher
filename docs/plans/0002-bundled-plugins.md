# keyboard-launcher: bundled plugins

Revision 47, 2026-12-20. [`0001-initial.md`](0001-initial.md) is the base specification. [`0002-bundled-plugins-impl.md`](0002-bundled-plugins-impl.md) is the implementation part.

## 1. Scope

This specification defines the plugins that ship with keyboard-launcher. Each one is a plugin library under the 0001 ABI (0001 section 10). The trigger patterns are examples. The configuration defines the actual triggers.

| Plugin | Purpose |
|---|---|
| `mpv` | Search, random selection and playback of a video library in mpv. |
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

- An item matches when the host's `filter match` service (0001 section 10.3) returns a match for the filter and the item's filter fields. Every term, including each repetition, must have its own non-overlapping occurrence in the fields, compared after Unicode simple case folding.
- An empty filter matches every item, unless a plugin section specifies otherwise.
- Matching doesn't change the item order. Each plugin defines its own order.

### 2.2 Settings

- Integer settings are decimal strings. A malformed or out-of-range value fails `create` with a diagnostic.
- Boolean settings are the strings `true` or `false`. Any other value fails `create` with a diagnostic.
- Path settings expand a leading `~` through the host's `expand path` service (0001 section 10.3). Relative paths resolve against the config directory (0001 section 10.3).

### 2.3 Texts

- User-facing texts, including item outcomes and diagnostics, follow [`0003-i18n.md`](0003-i18n.md).

### 2.4 Unavailable backends

- When a plugin's backend is unreachable (missing socket, daemon or bus service), the query reports a plugin diagnostic (0001 section 7.6) that describes the problem. The plugin logs the cause.
- A backend failure doesn't fail `create`. The plugin connects again on the next query.

## 3. mpv

The plugin searches a video library, selects random videos from it and plays videos in mpv. It communicates with mpv over the JSON IPC socket (`--input-ipc-server`).

| Setting | Default | Meaning |
|---|---|---|
| `root` | required | Library directory. The scan is recursive. |
| `extensions` | none | File extensions of the library, without the dot, ASCII case-insensitive. |
| `hide_dot_directories` | `true` | Skip directories below `root` with a name that starts with `.`. |
| `order` | `bytewise` | Search order of the library: `bytewise`, `filesystem` or `collate` (section 3.2). |
| `collation` | first preferred language | BCP 47 language tag of the `collate` order, empty for the root collation. Only `collate` uses it. |
| `socket` | required | Path of mpv's IPC socket. |
| `player` | `mpv` | Player argv prefix. |
| `random_prefix` | `mpv random` | Leading words that select random mode. |
| `random_count` | 12 | Maximum number of videos per random query, each with a different filename. |
| `random_repeat_delay` | 0 | Number of random generations that exclude a shown video from the draw, 0 to disable (section 3.2). |
| `status_query` | `mpv` | Words that select status mode. |
| `timeout_ms` | 200 | Deadline for one IPC exchange. |
| `append_keeps_shown` | `true` | "Add to playlist" returns "keep results" instead of "hide". |

### 3.1 Library

- The library contains every regular file below `root` with an extension from `extensions`. The scan follows symbolic links to files, but not symbolic links to directories. It skips and logs unreadable directories.
- With `hide_dot_directories`, the scan skips directories below `root` with a name that starts with `.`. The rule doesn't apply to files or to `root` itself.
- If `extensions` is missing or empty, search and random queries report a plugin diagnostic that describes this and don't return items. `create` doesn't fail.
- The plugin scans the library on the first search or random query and caches it for the instance's lifetime. A reload therefore causes a new scan. If `root` is missing or unreadable, the query reports a plugin diagnostic, and the next query scans again.
- A file's relative path is its path relative to `root`. Its name is the last path component without the extension.

### 3.2 Queries

The instance triggers on `any`. The plugin splits the query on ASCII whitespace into words and selects one of three modes. Mode selection compares whole query words with the words of `status_query` and `random_prefix`, ASCII case-insensitively.

- Status mode applies when the words equal the words of `status_query`. It shows the status item and the playlist (section 3.4) without search results. When mpv is unreachable, it shows only a plugin diagnostic (section 2.4).
- Random mode applies when the leading words equal the words of `random_prefix`. The remaining words filter the candidates. Each generation draws matching files uniformly without replacement and skips a file if the selection already contains the same filename in another directory. The comparison is bytewise and includes the extension. The draw ends at `random_count` items or when no matching files remain. The plugin pushes the items in draw order.
- With a `random_repeat_delay` of N > 0, the plugin counts random generations and marks the filename of each pushed video with the current count. The mark excludes all files with this filename from the draw in the next N random generations. If the plugin pushes the filename again, the new count replaces the old one.
- If the files without an active mark don't fill the selection, the plugin draws the remaining items uniformly from the excluded matching files. These videos repeat before N generations pass.
- All filter words share one count. A random query increases the count if its generation is still current after the push, also without matching files. Canceled queries, failed library scans and the other modes don't change the count or the marks. The marks exist only in memory for the instance's lifetime.
- Search mode applies otherwise. Every word filters the library, and `order` defines the order of the results.
- `bytewise` orders by relative path bytewise.
- `filesystem` uses the scan order. A directory's files come in the order of the filesystem listing, then the contents of each subdirectory in listing order. The order can change when the directory contents change.
- `collate` orders by relative path, one path component at a time, so each directory's subtree is contiguous. The comparison of components uses the Unicode Collation Algorithm with the CLDR tailoring for `collation`, and digit sequences compare by numeric value. Ill-formed UTF-8 compares as U+FFFD. Paths with equal collation use the `bytewise` order. A tag without collation data uses the root collation. `create` logs the tag, its source and the applied collation data. A malformed tag fails `create`.
- The filter (section 2.1) applies to the relative path without the extension. A word can occur anywhere in it, across punctuation and word boundaries. `encore`, `remaster live` and `2019 par` match `Concerts/[Live 2019]-Encore (Remastered) part 2`. `remastered3` doesn't match it.
- The layout is `list` in status mode and `grid` in the other modes.
- Only status mode contacts mpv for a query. The plugin opens one connection per query and per invoke and closes it afterwards.

The completion of a random or status mode item is the unchanged current query. Tab therefore re-runs the query (0001 section 7.4). This selects new random items or refreshes the player state and playlist. Search items don't have a completion.

### 3.3 Video items

- The key is the relative path, the title is the name and the subtitle is the relative path.
- The table below lists the actions in order. Play and Play in a loop return "hide". Add to playlist returns "keep results" with `append_keeps_shown` and "hide" without it. This also applies when it uses the follow-up `spawn` of Play (0001 section 10.6). With "keep results", the random selection and the scroll position don't change.

| Label | Kind | Effect |
|---|---|---|
| Play | `invoke` | Sends `quit` to a reachable mpv, then sets a follow-up `spawn` of `player` plus `--input-ipc-server=<socket>` plus the absolute path. |
| Add to playlist | `invoke` | Sends `loadfile <absolute path> append-play`. When mpv is unreachable, same behavior as Play. |
| Play in a loop | `invoke` | Same as Play, with `--loop-file=inf` before the path. |
| Open directory | `open` | Absolute path of the containing directory. |

- After `quit`, the plugin waits until the socket rejects connections or no longer exists, for at most `timeout_ms`. Without this wait, the exiting mpv could remove the socket of the new mpv process. After the deadline, the plugin logs the timeout and starts the new process.
- The plugin logs an error reply or timeout of `loadfile` and doesn't start a process.

### 3.4 Status mode

- One IPC exchange reads `media-title`, `pause` and `playlist`. An error reply to any of them counts as unreachable.
- The status item is first. Its title is the media title and its subtitle shows whether playback is paused. Its image is the icon theme name `media-playback-pause` during playback or `media-playback-start` while paused.
- mpv without media reports `media-title` as unavailable. The title then shows that mpv isn't playing media.
- While mpv switches entries, the current playlist entry differs from the playing one, and `media-title` can still describe the previous entry. The title is then the current entry's name.
- The status item's title and every entry name omit a trailing extension from `extensions`, including its dot, compared ASCII case-insensitively.
- Its first action, "Toggle pause", is an `invoke` that cycles `pause` and returns "keep shown". The re-run query then shows the new state.
- With two or more playlist entries, the second action is "Remove from playlist". This `invoke` sends `playlist-remove current` and returns "keep shown". mpv then plays the next entry, or ends playback if there isn't one.
- The Next item is second if an entry exists after the current one. The Previous item comes after it if an entry exists before the current one. Without a current entry, both are absent.
- With two or more playlist entries, one item per entry comes next, in playlist order. All items count toward the item cap.
- Next and Previous each have a single `invoke` action with the same label. It sends `playlist-next` or `playlist-prev` without flags and returns "keep shown". The subtitle is the name of the entry after or before the current one. The images are the icon theme names `media-skip-forward` and `media-skip-backward`.
- An entry's name is its `title`, else the last `/`-separated component of its `filename`, else the whole `filename`.
- An entry item's key is `/playlist/`, its 0-based index, `/` and its `filename`. The `filename` associates the key with one file when the playlist changes between queries.
- An entry item's title is the entry's name and its subtitle is the `filename`. For a `filename` below `root`, the subtitle omits `root` and the `/` after it. The current entry has the status item's image, all others have `video-x-generic`. Only the current entry's item has the highlight (0001 section 6.1).
- An entry item has two `invoke` actions that return "keep shown". "Jump to" sends `playlist-play-index` and "Remove from playlist" sends `playlist-remove`, each with the index from its key. Removing the current entry has the same effect as the removal in the status item. The plugin doesn't search for an entry that moved after the query. The action then affects the entry that is currently at that index.

### 3.5 Thumbnails

Thumbnails are a build option. They apply to video items and to playlist entry items with a `filename` below `root`. Playlist entries don't require a library scan. All other entries show their icon, and so do all items if the build excludes the option.

- The plugin immediately pushes items with their icon and sends thumbnails later through `set image`. Plugin-owned threads generate thumbnails for the latest visibility set first, and only for keys that were visible.
- A thumbnail is a JPEG of the frame at 10 % of the video's duration, with a maximum size of 512 by 512 pixels.
- The thumbnail's file name in the private directory depends only on the source file: the 16 lowercase hex digits of the 64-bit FNV-1a hash of the absolute path, plus `.jpg`. In a persistent private directory (0001 section 6.2), thumbnails remain after reloads and restarts.
- A thumbnail is valid while its modification time equals the source file's modification time. The plugin writes a new thumbnail under a temporary name in the same directory, sets its modification time and renames it to the final name.
- The plugin logs a failed generation and doesn't repeat it during the instance's lifetime. The item continues to show its icon.

A typical instance has a single `any` trigger, `private_dir: "persistent"` and `show_highlights: true`.

## 4. freerdp

The plugin launches connections from a static list.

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

- The plugin reads the file during `create`. Every violation below fails `create` with a diagnostic that includes the line. The `reload` response contains it (0001 section 8.3).
- These are violations: parse errors, a missing `connections` list, unknown keys, a connection without `name` or `argv`, an empty `name`, duplicate names, an empty `argv`, and `argv` elements that are not strings. An empty `connections` list is valid.
- The last path component of `argv[0]`, the text after its last `/`, must be `xfreerdp`, `wlfreerdp`, `sdl-freerdp`, `sdl2-freerdp` or `sdl3-freerdp`, each optionally followed by `3`. A directory part such as `/usr/bin/` is valid. The plugin doesn't check it, and spawn resolves it (0001 section 6.3).
- The arguments after `argv[0]` must contain exactly one that starts with `/v:` and has a non-empty value, and at most one that starts with `/u:`. The prefix comparison is exact, including case.

### 4.2 Items

- Items are in file order. The layout is `list`, and items don't have a completion.
- Every item has the same image from `icon`. A value that contains `/` is a path setting (section 2.2) and becomes a `file` image. Any other value is a theme icon name and becomes an `icon` image. An empty value fails `create` with a diagnostic.
- The Icon Naming Specification doesn't define a remote desktop icon and doesn't contain the default `preferences-desktop-remote-desktop`. If the theme doesn't contain it, the item shows the host's fallback image.
- The key and title are the name.
- The subtitle is the `/v:` value. If `/u:` has a non-empty value, that value and `@` precede it, such as `me@10.0.0.5`. The subtitle shows both values verbatim, including a port or domain.
- When an argument after `argv[0]` starts with `/p:`, the subtitle ends with a space and `(⚿)` (`U+26BF SQUARED KEY`), such as `me@10.0.0.5 (⚿)`. Items don't show the password.
- Capture 1 filters (section 2.1) over the name and the subtitle without the password hint. Without a filter, the plugin lists all connections.

### 4.3 Actions

| Label | Kind | Payload |
|---|---|---|
| Connect | `spawn` | `argv`. |
| Copy command | `copy` | `argv` as a POSIX shell command line. |

- The command line joins the arguments with single spaces. An argument that consists only of ASCII letters, digits and the characters `_ @ % + = : , . / -` is unquoted. Any other argument, including an empty one, has `'` quotes around it, and each `'` inside it becomes `'\''`.
- The copied command includes a `/p:` argument in plain text. The copy is `sensitive` (0001 section 6.3) only if such an argument exists.

The regex `rdp(?:\s+(.*))?` is an example trigger.

## 5. dns

The plugin looks up DNS records with the syntax `dns <type> <domain>`.

| Setting | Default | Meaning |
|---|---|---|
| `debounce_ms` | 300 | Delay before a lookup starts. |
| `timeout_ms` | 2000 | Deadline for one lookup, including retries. |
| `icon` | `internet-services` | Image of every item, an icon theme name or a path, with the rules of section 4.2. |

- The default `internet-services` is not part of the Icon Naming Specification. If the theme doesn't contain it, the item shows the host's fallback image.

### 5.1 Triggers and types

- The instance has two triggers. The lookup trigger captures type (1) and domain (2). The domain ends the query, and only ASCII whitespace separates it from the type. The suggestion trigger captures an optional partial type (1), which ends the query.
- The supported types are `A`, `AAAA`, `CAA`, `CNAME`, `MX`, `NS`, `PTR`, `SOA`, `SRV` and `TXT`, followed by the pseudo-type `IDN` (section 5.8), in this order. They match ASCII case-insensitively, and the plugin always writes them in uppercase.
- The layout is `list` for both triggers. Every item, including suggestions and outcome items, has the same image from `icon`.

### 5.2 Type suggestions

- On the suggestion trigger, the plugin pushes the supported types with a name that starts with the partial type, ASCII case-insensitively, in the order of section 5.1. An unset or empty partial type lists all types. The plugin pushes suggestions without a delay.
- A suggestion's title is the type. Suggestions don't have actions. Only `IDN` has a subtitle, since it isn't a record type. It describes the conversion between Unicode and punycode without a lookup.
- For a set partial type, the completion is the query with the partial type replaced by the type and a space, such as `dns MX ` for `dns m`. For an unset partial type, it is the query without trailing whitespace, a space, the type and a space.

### 5.3 Lookups

- This section applies to every type except `IDN`, which doesn't use the network.
- On the lookup trigger, `query` first calls the host's `wait` service with `debounce_ms` (0001 section 10.3). It returns without a lookup if the host canceled the generation during the wait. During fast typing, only the latest query therefore uses the network. The plugin abandons a running lookup on cancellation.
- The plugin looks up the domain as an absolute name and accepts a trailing dot. It doesn't append resolver search domains.
- The plugin sends a domain with a non-ASCII character in its ACE form (section 5.7). A conversion error counts as an invalid domain name. The plugin sends an ASCII domain unchanged.
- For `PTR`, the plugin converts an IPv4 or IPv6 literal to its reverse name under `in-addr.arpa` or `ip6.arpa`. It sends any other domain unchanged. The queried name is the name in the DNS request.
- Lookups use class `IN` and the system's configured recursive resolvers. They don't use the hosts file or other name service sources.
- A failure without a usable response reports a plugin diagnostic that describes the problem and doesn't return items. This includes an unknown type, an invalid domain name, a missing resolver configuration, unreachable resolvers, the `timeout_ms` deadline and a malformed response. The plugin logs the cause.

### 5.4 Response items

A response produces these items in order:

1. One outcome item when the response code is not `NOERROR`, or when it is `NOERROR` and the answer doesn't contain a record of the queried type.
2. One record item per answer record, in answer order, including the records of a CNAME chain.

- The outcome item's title is the response code's mnemonic from the IANA DNS RCODE registry, verbatim and untranslated, such as `NXDOMAIN`, `SERVFAIL` or `REFUSED`. For an unregistered code, it is `RCODE` followed by the decimal value. For a `NOERROR` response without records of the queried type, it is `NODATA` (RFC 2308).
- The outcome item's key is its title. It doesn't have a subtitle, actions or a completion.

### 5.5 Record items

- The key is the record's position in the answer, in decimal. Items don't have a completion.
- The title is the record data in the clean form of section 5.6.
- The subtitle joins up to three parts with ` · `. It is empty if all parts are absent.
  1. The type, when it differs from the queried type or the owner differs from the queried name. The comparison of owner and queried name uses the ACE form, is ASCII case-insensitive and ignores a trailing dot.
  2. The owner in clean form, under the same condition as the type.
  3. The ACE title, when it differs from the title (section 5.7).
- Examples are `CNAME · www.example.com`, `10 xn--bcher-kva.example` for the title `10 bücher.example`, and `CNAME · www.bücher.example · shop.xn--bcher-kva.example`.

The table lists the actions in order. Each action is present only for the types in its row.

| Label | Kind | Types | Payload |
|---|---|---|---|
| Copy | `copy` | all | The title. |
| Copy as punycode | `copy` | all | The ACE title. Present only when it differs from the title. |
| Look up A | `set_query` | `CNAME`, `NS`, `MX`, `SRV`, `PTR` | The lookup query for type `A` and the target name in clean form. |
| Look up AAAA | `set_query` | `CNAME`, `NS`, `MX`, `SRV`, `PTR` | The lookup query for type `AAAA` and the target name in clean form. |
| Look up PTR | `set_query` | `A`, `AAAA` | The lookup query for type `PTR` and the address. |
| Copy as zone line | `copy` | all | The record as a zone file line (section 5.6). |

- A lookup query is the current query with a new type and domain (section 5.1). The configured trigger text before them doesn't change. The target name has the same form as in the title, and the lookup converts it back (section 5.3).
- A target of `.` marks a null MX (RFC 7505) or an unavailable SRV service. It doesn't have the actions "Look up A" and "Look up AAAA".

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

- Names contain the escapes `\.` for a dot inside a label and `\\` for a backslash. The clean form omits the trailing dot, except for the root name `.`, and shows names in Unicode if section 5.7 permits it. The zone form writes every name absolute, with its trailing dot, in the received ACE form.
- The clean form concatenates TXT strings without quotes or separators. This reassembles values split into 255-byte strings, such as DKIM keys. A `\` inside them is literal. The zone form quotes each string, escapes `"` and `\` with a backslash and separates the strings by spaces.
- In both forms, ASCII control bytes, DEL and bytes outside valid UTF-8 become `\DDD`, the three-digit decimal byte value (RFC 1035). Valid UTF-8 is literal. Every text is therefore one line of valid UTF-8.
- A zone line is the owner, the TTL in seconds, `IN`, the type and the record data in zone form, joined by single spaces, such as `www.example.com. 300 IN CNAME example.net.`.
- The plugin writes an unsupported type as its IANA mnemonic, or as `TYPE` followed by its decimal value if a mnemonic doesn't exist (RFC 3597).

### 5.7 Internationalized names

- Conversion in both directions uses UTS #46 with nontransitional processing, CheckBidi and CheckJoiners. It doesn't use the STD3 rules, since they reject `_` labels such as `_dmarc`.
- The clean form shows a name in Unicode when the name contains a label that starts with `xn--`, ASCII case-insensitively, and converts without an error. For a name with an escape (section 5.6) or a conversion error, it shows the whole name as received.
- This applies to names in record data and owners in the subtitle. The plugin doesn't convert TXT strings and CAA values.
- The ACE title is the title with every converted name in its received ACE form.
- The ACE title in the subtitle helps the user detect lookalike names, since a Unicode title can contain a homograph.

### 5.8 IDN conversion

The pseudo-type `IDN` converts the domain of the lookup trigger between its Unicode and ACE forms. The conversion is local and immediate, without the `debounce_ms` delay.

- A domain with a non-ASCII character converts to ACE. Any other domain converts to Unicode. The conversion follows section 5.7, uses the input domain without the escapes of section 5.6, and preserves a trailing dot.
- A conversion error reports a plugin diagnostic that describes the problem and doesn't return items.
- Otherwise the plugin pushes one item. Its key and title are the converted domain. Its subtitle is the input domain, or empty if that equals the title.
- Its completion is the lookup query (section 5.5) for type `IDN` and the title. Tab therefore inserts the converted domain into the query, and the next conversion shows the other form. The item doesn't have a completion when the title equals the input domain, or when the query doesn't end with the type and domain.
- Its only action is a `copy` of the title. The label is "Copy punycode" when the input domain contains a non-ASCII character, "Copy IDN" when the title contains one, and "Copy" when both are ASCII.

The regex `dns\s+(\S+)\s+(\S+)` is an example lookup trigger. The regex `dns(?:\s+(\S*))?` is an example suggestion trigger.

## 6. virsh

The plugin lists, boots and shuts down libvirt domains through the libvirt C API and opens them in a viewer.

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
- `dialog-error` and `system-suspend` are part of the Icon Naming Specification. The `media-playback-*` defaults are not. If the theme doesn't contain an icon, the item shows the host's fallback image.
- The plugin authenticates without interaction. A URI that requires credentials fails like an unreachable daemon (section 2.4).

### 6.1 States

Every defined domain is either active or inactive. An active domain shows the state from libvirt.

| Domain | Subtitle state | Image |
|---|---|---|
| Active, paused | Paused | `icon_paused` |
| Active, suspended by guest power management | Suspended | `icon_suspended` |
| Active, crashed | Crashed | `icon_crashed` |
| Active, any other state | Running | `icon_running` |
| Inactive | Stopped | `icon_stopped` |

- libvirt doesn't report a booting state. After a shutdown request, a domain is still running until the guest powers off. The plugin therefore doesn't show a booting or shutting-down state.

### 6.2 Queries and items

- A query lists all defined domains. Active domains are first. Each group is in bytewise order by title, then bytewise by name for equal titles.
- Capture 1 filters (section 2.1) over the title and the name. Without a filter, the plugin lists all domains.
- The layout is `list`, and items don't have a completion.
- The key is the domain name. The title is the domain's title metadata if present and non-empty, otherwise the name.
- The subtitle joins these parts with ` · `: the state from section 6.1, `autostart` if the domain starts with the host, and the IP address if an active domain has one. An example is `Running · autostart · 192.168.122.14`.
- The IP address comes from the DHCP leases of libvirt's own networks. The plugin doesn't query a guest agent. It uses the first IPv4 address over the domain's interfaces in definition order, otherwise the first IPv6 address. On a network without libvirt DHCP, a domain doesn't have an IP address.

### 6.3 Actions

The table lists the actions in order. Each action is present only for the groups in its row.

| Label | Kind | Groups | Effect |
|---|---|---|---|
| Open in virt-viewer | `spawn` | all | `viewer` plus `--connect <uri> --attach <name>`. |
| Boot | `invoke` | Stopped | Starts the domain. |
| Send shutdown request | `invoke` | Running | Requests a guest shutdown. |
| Send reboot request | `invoke` | Running | Requests a guest reboot. |
| Copy IP address | `copy` | active | The IP address of section 6.2. Present only when the domain has one. |
| Copy name | `copy` | all | The domain name. |
| Copy UUID | `copy` | all | The domain UUID in lowercase 8-4-4-4-12 form. |
| Force off | `invoke` | active | Stops the domain immediately, equivalent to a power loss. |

- The viewer of an inactive domain opens empty. Opening the viewer doesn't boot the domain.
- Paused, suspended and crashed domains don't have the shutdown and reboot requests, since their guest can't process them.
- Send shutdown request and Send reboot request don't force the operation. Force off is last and is therefore not the default action.
- A successful `invoke` returns "keep shown", and the re-run query shows the new state. A failure, such as a missing domain or a state change after the query, reports a plugin diagnostic that describes the problem and returns "keep results". The plugin logs the cause.

The regex `virsh(?:\s+(.*))?` is an example trigger.

## 7. pass

The plugin reads credentials from exactly one Secret Service collection on the session bus (`org.freedesktop.secrets`).

| Setting | Default | Meaning |
|---|---|---|
| `collection` | required | Collection label, or a D-Bus object path when the value starts with `/`. |
| `username_attributes` | `[UserName, username, user]` | Attribute names for the username, in lookup order. |
| `username_skip_label_name` | `false` | Skip a username value equal to the label's name (section 7.1). |
| `icon` | `password-copy` | Image of every item, an icon theme name or a path, with the rules of section 4.2. |

- The plugin accesses only the configured collection.
- `username_attributes` is a list of strings. An empty list or an empty name fails `create` with a diagnostic.

### 7.1 Items

- A query lists the collection's items without retrieving secrets. The layout is `list`, and items don't have a completion.
- The key is the item's D-Bus object path, which is unique within the service.
- The title is the item's `Path` attribute without its leading `/` if that is non-empty, such as `nas/samba`. KeePassXC provides this attribute, relative to its exposed group. Otherwise the title is the item label, verbatim. The label already contains a folder path with services such as KWallet. For an item without both, the title is the object path, since a title is required.
- The username is the value of the first attribute in `username_attributes` that is present with a non-empty value. If all are absent or empty, the item doesn't have a username.
- With `username_skip_label_name`, a value equal to the label's name counts as absent, and the plugin checks the next attribute. The label's name is the text after its last `/`, or the whole label without one. The comparison is bytewise and uses the label even if the title comes from `Path`. KWallet doesn't store a username and writes the label's name into username attributes, which duplicates the title.
- The subtitle is the username, or empty.
- Every item has the same image from `icon`, with the rules of section 4.2.
- The default `password-copy` is not part of the Icon Naming Specification. If the theme doesn't contain it, the item shows the host's fallback image.
- The order is bytewise by title. Capture 1 filters (section 2.1) over the title and the username.

### 7.2 Actions

| Label | Kind | Effect |
|---|---|---|
| Copy secret | `invoke` | Fetches the secret and sets a follow-up `copy` with the `sensitive` flag (0001 sections 6.3 and 10.6). |
| Copy username | `copy` | The username. Present only when the item has one. |

- The plugin fetches the secret only on activation, not during a query. It doesn't store a copy after `invoke` returns.
- If the item is locked, "Copy secret" requests an unlock and waits for the service's prompt to complete. If the user dismisses the prompt, it returns "hide" without a follow-up.
- A failed retrieval, such as a lost service, a failed unlock, a missing item or a secret that is not valid UTF-8, reports a plugin diagnostic that describes the problem and returns "keep results", so the diagnostic is visible (0001 section 10.6). The plugin logs the cause.

### 7.3 Locked collection

- While the collection is locked, a query lists a single item instead of the collection's items. Its title instructs the user to unlock the collection and includes the collection label. Its only action, "Unlock", is an `invoke`.
- "Unlock" requests an unlock and waits for the service's prompt to complete. On success it returns "keep shown", and the re-run query lists the items. If the user dismisses the prompt, it returns "keep results". A failure reports a plugin diagnostic and returns "keep results".
- A query doesn't request an unlock. Prompts therefore don't open during typing.

### 7.4 Errors

- For an unreachable service, section 2.4 applies.
- A label that matches zero or multiple collections, and a path without a collection, report a plugin diagnostic that describes the problem.
- The plugin and the service negotiate the transport encryption of the session. The plugin prefers an encrypted algorithm and accepts `plain`.

The regex `pass(?:\s+(.*))?` is an example trigger.

## 8. calc

The plugin evaluates the whole query as an arithmetic expression, without a prefix, and converts the result between units of a fixed set.

| Setting | Default | Meaning |
|---|---|---|
| `help_prefix` | none | Query prefix that lists the functions and constants instead of evaluating (section 8.9). |

- An empty `help_prefix` fails `create`, since every query would be a help query.

### 8.1 Syntax

- Numbers are decimal with an optional fraction after `.` and an optional exponent (`2.5`, `.5`, `1e-3`). The decimal separator doesn't depend on the locale. An `e` directly after a number starts an exponent only when a digit, or a sign and a digit, follows. `5eV` is therefore `5` followed by the unit `eV`.
- Integer literals in other bases start with `0x` (hexadecimal), `0o` (octal) or `0b` (binary), such as `0xff`. The prefix is lowercase. Hexadecimal digits match ASCII case-insensitively.
- Operators, from lowest to highest precedence, are `+ -`, `* /`, unary `-` and `^`. `^` is right-associative and has higher precedence than unary minus, so `-2^2` is `-4`. Parentheses group expressions. The parser ignores whitespace.
- Functions have one parenthesized argument: `sqrt`, `cbrt`, `abs`, `exp`, `ln`, `log` (base 10), `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `floor`, `ceil` and `round`. Angles are in radians. The constants are `pi` and `e`. Names are lowercase and match exactly.
- The expression ends at a letter or `°` after a complete operand. The rest of the query is its unit part (section 8.5). Since implicit multiplication doesn't exist, a trailing name can only be a unit.
- A query that is not a complete expression, such as `3+` or `sqrt(`, doesn't return items. The section is therefore absent during typing. The plugin doesn't report an error in a complete part, as in `1/0 +`, until the whole query is complete.
- An expression with more than 200 nested levels of parentheses, function arguments, unary minus and exponents counts as incomplete.

### 8.2 Values

Results don't depend on hardware floating point. Every value is either exact or approximate.

- An exact value is a rational number of unbounded precision. The parser reads number literals exactly, so `0.1+0.2` is `0.3`.
- `+`, `-`, `*`, `/`, `abs`, `floor`, `ceil`, `round` and `^` with an integer exponent return exact values for exact operands. `round` rounds halves away from zero. `0^0` is `1`.
- `sqrt` and `cbrt` of an exact value are exact when the root is rational, such as `sqrt(9/4)`, and approximate otherwise.
- `pi`, `e`, the other functions and `^` with a non-integer exponent return approximate values. Any operation with an approximate operand also returns an approximate value.
- An approximate value is a binary floating-point number with a 256-bit significand. Each operation rounds correctly to nearest. An exact operand is first rounded the same way. Errors accumulate across operations, so `sin(pi)` returns a very small nonzero value instead of `0`.
- If the numerator or denominator of an exact value would exceed 100 000 decimal digits, the plugin computes an approximate value instead. This applies to literals such as `1e999999` and powers such as `3^1000000`.
- If the exact text (section 8.4) of a final exact value would exceed 10 000 characters, the plugin also shows an approximation. Titles and completions therefore stay within the item limits.

### 8.3 Errors

A complete expression without a finite real result reports a plugin diagnostic that describes the problem and doesn't return items. This includes division by zero, `0` raised to a negative power, a negative base with a non-integer exponent, `sqrt`, `ln` or `log` outside their domains, `asin` or `acos` outside `[-1, 1]`, and an approximate value with a magnitude beyond the floating-point exponent range.

### 8.4 Result item

A query without a unit part pushes one item, unless the title equals the query without surrounding whitespace and the subtitle doesn't show an approximation. A lone number such as `42` or `-5` therefore doesn't return an item, but `1e3`, `0xff` and `pi` do. The item's first action, "Copy", is a `copy` of the title. When the subtitle shows the decimal approximation, a second action "Copy approximation" copies it without the `≈ ` mark.

| Result | Title | Subtitle |
|---|---|---|
| Exact, finite decimal expansion | The exact decimal, such as `0.3` or `-12.125`. | The query. |
| Exact, infinite decimal expansion | The reduced fraction, such as `2/3` or `-1/7`. | `≈ ` followed by the decimal approximation. |
| Approximate | The decimal approximation. | The query. |

- Exact decimals are positional, without trailing zeros and without a `.` for integers.
- A decimal approximation is correctly rounded to 50 significant digits, without trailing zeros. It is positional when its magnitude is at least `1e-10` and below `1e50`. Otherwise it is a mantissa with one digit before the `.`, then `e` and the decimal exponent, such as `6.02214076e23`.
- The completion is the title, in parentheses when it is a fraction or negative. After Tab, further input therefore applies to the whole result: `2/3` completes to `(2/3)`, and a following `^2` squares the whole fraction. A calculation after an approximation uses its decimal text, read exactly.

### 8.5 Unit conversion

The unit part has one of three forms. Whitespace sequences inside it count as one space, and `to` matches only as a whole word.

| Form | Example | Items |
|---|---|---|
| `<source>` | `5 km` | One per other unit of the source's kind, in table order (section 8.6). |
| `<source> to <target>` | `5 km to mi` | One for the target. |
| `to <base>` | `255 to hex` | One for the base (section 8.7). |

- Units match the symbols and aliases of section 8.6 exactly, including case.
- A source or target that is not a unit of the set doesn't return items, since the user can still be typing it.
- A source and target of different kinds, a base target after a source unit, and a unit target without a source report a plugin diagnostic and don't return items.
- The expression's value is in the source unit. The plugin converts it through the kind's base unit. Conversion of an exact value returns an exact value, except for `rad` and `pc`, since their conversions use `pi`.
- Temperatures are absolute values. `10 C to F` is `50`.

A conversion item's title is the converted value, a space and the symbol, such as `0.3048 m` for `1 ft`.

- The value is the exact decimal when its expansion is finite, otherwise the decimal approximation of section 8.4. The title doesn't contain fractions, since conversion factors make most fractions unreadable.
- The subtitle is the unit's name from section 8.6. `≈ ` precedes it when the title's value is rounded.
- The key is the target symbol. The layout is `list`.
- The completion is the exact value in the completion form of section 8.4, a space and the symbol, such as `(78125/25146) mi`. Further calculations with the completion are therefore exact.
- The actions are "Copy", a `copy` of the value, and "Copy with unit", a `copy` of the whole title.

### 8.6 Units

The base of each kind is the unit with the value 1. The base for temperature is `K`. Values are exact definitions in that base. Names are translated texts (section 2.3).

Related units, such as metric lengths, form a group. Units in a group are in ascending order of size. The groups of a kind are in ascending order of their smallest unit. Temperature units are in the order `K`, `C`, `F`.

| Kind | Symbol (aliases) | Name | Value |
|---|---|---|---|
| Length | `nm` | nanometer | 10^-9 |
| | `um` | micrometer | 0.000001 |
| | `mm` | millimeter | 0.001 |
| | `cm` | centimeter | 0.01 |
| | `m` | meter | 1 |
| | `km` | kilometer | 1000 |
| | `in` | inch | 0.0254 |
| | `ft` | foot | 0.3048 |
| | `yd` | yard | 0.9144 |
| | `mi` | mile | 1609.344 |
| | `nmi` | nautical mile | 1852 |
| | `au` | astronomical unit | 149597870700 |
| | `ly` | light-year | 9460730472580800 |
| | `pc` | parsec | 149597870700 × 648000/pi |
| Mass | `ug` | microgram | 10^-9 |
| | `mg` | milligram | 0.000001 |
| | `g` | gram | 0.001 |
| | `kg` | kilogram | 1 |
| | `t` | tonne (metric) | 1000 |
| | `oz` | ounce | 0.028349523125 |
| | `lb` | pound | 0.45359237 |
| | `st` | stone | 6.35029318 |
| Temperature | `K` | kelvin | x |
| | `C` (`degC`, `°C`) | degree Celsius | x + 273.15 |
| | `F` (`degF`, `°F`) | degree Fahrenheit | (x + 459.67) × 5/9 |
| Volume | `ul` | microliter | 0.000001 |
| | `ml` (`mL`) | milliliter | 0.001 |
| | `cm^3` | cubic centimeter | 0.001 |
| | `cl` | centiliter | 0.01 |
| | `dl` | deciliter | 0.1 |
| | `l` (`L`) | liter | 1 |
| | `m^3` | cubic meter | 1000 |
| | `tsp` | teaspoon | 0.00492892159375 |
| | `tbsp` | tablespoon | 0.01478676478125 |
| | `fl oz` | US fluid ounce | 0.0295735295625 |
| | `cup` | US cup | 0.2365882365 |
| | `gal` | US gallon | 3.785411784 |
| | `imp gal` | imperial gallon | 4.54609 |
| Area | `mm^2` | square millimeter | 0.000001 |
| | `cm^2` | square centimeter | 0.0001 |
| | `m^2` | square meter | 1 |
| | `ha` | hectare | 10000 |
| | `km^2` | square kilometer | 1000000 |
| | `ft^2` | square foot | 0.09290304 |
| | `acre` | acre | 4046.8564224 |
| | `mi^2` | square mile | 2589988.110336 |
| Speed | `km/h` | kilometer per hour | 5/18 |
| | `m/s` | meter per second | 1 |
| | `mph` | mile per hour | 0.44704 |
| | `kn` | knot | 463/900 |
| Data size | `bit` | bit | 1/8 |
| | `kbit` | kilobit | 125 |
| | `Mbit` | megabit | 125 × 10^3 |
| | `Gbit` | gigabit | 125 × 10^6 |
| | `Tbit` | terabit | 125 × 10^9 |
| | `B` | byte | 1 |
| | `kB` | kilobyte | 1000 |
| | `MB` | megabyte | 10^6 |
| | `GB` | gigabyte | 10^9 |
| | `TB` | terabyte | 10^12 |
| | `PB` | petabyte | 10^15 |
| | `EB` | exabyte | 10^18 |
| | `KiB` | kibibyte | 2^10 |
| | `MiB` | mebibyte | 2^20 |
| | `GiB` | gibibyte | 2^30 |
| | `TiB` | tebibyte | 2^40 |
| | `PiB` | pebibyte | 2^50 |
| | `EiB` | exbibyte | 2^60 |
| Duration | `ns` | nanosecond | 10^-9 |
| | `us` | microsecond | 0.000001 |
| | `ms` | millisecond | 0.001 |
| | `s` | second | 1 |
| | `min` | minute | 60 |
| | `h` | hour | 3600 |
| | `d` | day | 86400 |
| | `wk` | week | 604800 |
| | `yr` | Julian year | 31557600 |
| Energy | `eV` | electronvolt | 1.602176634e-19 |
| | `J` | joule | 1 |
| | `kJ` | kilojoule | 1000 |
| | `MJ` | megajoule | 10^6 |
| | `GJ` | gigajoule | 10^9 |
| | `cal` | calorie | 4.184 |
| | `kcal` | kilocalorie | 4184 |
| | `BTU` | British thermal unit | 1055.05585262 |
| | `Wh` | watt-hour | 3600 |
| | `kWh` | kilowatt-hour | 3600000 |
| | `MWh` | megawatt-hour | 36 × 10^8 |
| | `GWh` | gigawatt-hour | 36 × 10^11 |
| Power | `mW` | milliwatt | 0.001 |
| | `W` | watt | 1 |
| | `kW` | kilowatt | 1000 |
| | `MW` | megawatt | 10^6 |
| | `GW` | gigawatt | 10^9 |
| | `hp` | horsepower | 745.69987158227022 |
| Pressure | `Pa` | pascal | 1 |
| | `hPa` | hectopascal | 100 |
| | `kPa` | kilopascal | 1000 |
| | `MPa` | megapascal | 10^6 |
| | `mbar` | millibar | 100 |
| | `bar` | bar | 100000 |
| | `mmHg` | millimeter of mercury | 133.322387415 |
| | `psi` | pound per square inch | 0.45359237 × 9.80665 / 0.0254^2 |
| | `atm` | standard atmosphere | 101325 |
| Angle | `grad` | gradian | 0.9 |
| | `deg` | degree | 1 |
| | `rad` | radian | 180/pi |
| | `turn` | turn | 360 |

- In the temperature rows, x is the value in that unit, and the result of the expression is in kelvin.
- `cal` is the thermochemical calorie, `BTU` is the International Table BTU and `hp` is mechanical horsepower. `cup` is 8 US fluid ounces, `tbsp` is a half and `tsp` a sixth of a US fluid ounce.
- `yr` is 365.25 days. `ly` is the distance that light travels in vacuum in one `yr`.

### 8.7 Bases

The base targets are `hex`, `oct`, `bin` and `dec`.

- The value must be an exact integer. Any other value reports a plugin diagnostic and doesn't return items.
- The title is the integer in that base with its literal prefix and lowercase digits, such as `0xff` or `-0b101`. `dec` returns the plain decimal integer.
- The subtitle is the base's name (hexadecimal, octal, binary, decimal). The completion follows section 8.4, and the only action is `copy` of the title.

### 8.8 Placement

Enter and Tab apply to the selected item, and the initial selection is in the first non-empty section (0001 section 7.5). Place the instance before all instances with an `any` trigger in the configuration.

### 8.9 Help items

- For a query that starts with `help_prefix` (byte-exact), the plugin shows help items and doesn't evaluate the query. The rest of the query is the filter (section 2.1) over the name and the description.
- The plugin pushes one item per function of section 8.1 in its order, then `pi` and `e`, up to the item cap.
- A function's title is its name followed by `(x)`. A constant's title is its name. The subtitle is a translated description. The key is the name.
- The completion of a function is its name and `(`. The completion of a constant is its name. Help items don't have actions.
- The instance requires a separate trigger for the prefix, since the expression trigger requires a digit.

The regex `(?=.*\d)[\d\s.+\-*/^()a-zA-Z°]+` and the prefix `?calc` are example triggers, with `help_prefix` set to `?calc`.

## 9. unicode

The plugin looks up Unicode code points by their `U+` notation or by the characters themselves, or searches them by name.

| Setting | Default | Meaning |
|---|---|---|
| `mode` | `notation` | `notation` reads capture 1 as hexadecimal digits, `name` as a filter over names, `character` as the characters to look up. Any other value fails `create`. |

- Every item has layout `list`. Its key and subtitle are the normalized notation: `U+`, then the value in uppercase hex, zero-padded to at least four digits. Sections 9.4 to 9.6 define the title, image and actions.
- Name data comes from the Unicode version of the system. The plugin doesn't require a specific version.

### 9.1 Notation mode

- Capture 1 contains the hexadecimal digits, matched ASCII case-insensitively. The maximum is six digits, including leading zeros.
- An empty capture doesn't return items, so the section is absent while the user types `U+`. A capture with a non-hex character, more than six digits or a value above `10FFFF` reports a plugin diagnostic and doesn't return items.
- Otherwise the plugin pushes one item for the code point.

### 9.2 Name mode

- Capture 1 filters (section 2.1) over a single field: the code point's Name property, or its control alias from section 9.4 if the property is absent. Code points without both have only a code point label and don't match.
- Unlike section 2.1, a filter without terms doesn't return items, since a list of all code points from `U+0020` on isn't useful.
- The plugin sorts matching items by the counts of the `filter rank` service (0001 section 10.3): whole words, then word prefixes, both highest first, then by ascending code point.
- The item cap applies after sorting.
- The search stops early when the host cancels the generation. A canceled search doesn't push items.

### 9.3 Character mode

- The plugin uses capture 1 verbatim, without trimming. It looks up whitespace like any other character, including `U+0020`, `U+00A0` and `U+3000`.
- An empty or unset capture doesn't return items.
- Every code point of the capture produces one item, in input order. The plugin skips a repeated code point, since keys are unique within a generation.
- The plugin stops at the item cap.
- For a sequence of several code points, such as an emoji ZWJ sequence, a flag or a combining sequence, the plugin lists the individual code points. It doesn't show a name for the whole sequence.

### 9.4 Title

The title is the first of these that exists:

1. The code point's Name property, which includes the algorithmic names of CJK unified ideographs and Hangul syllables.
2. Its first alias of type `control` in `NameAliases.txt`, such as `CHARACTER TABULATION` for `U+0009`.
3. Its code point label from the Unicode Standard: `<control-0080>`, `<private-use-E000>`, `<surrogate-D800>`, `<noncharacter-FDD0>` or `<reserved-0378>`.

### 9.5 Image

- A code point is printable when its general category is a letter, mark, number, punctuation or symbol (`L*`, `M*`, `N*`, `P*`, `S*`).
- A printable code point has a `text` image (0001 section 6.2) of the character itself. The image of a combining mark (`M*`) contains `U+25CC DOTTED CIRCLE` as its base character.
- Every other code point shows the fallback image.

### 9.6 Actions

| Label | Kind | Payload |
|---|---|---|
| Copy character | `copy` | The code point encoded as UTF-8, without the dotted circle. |
| Copy name | `copy` | The notation, a space and the title, such as `U+0041 LATIN CAPITAL LETTER A`. |

- Surrogates don't have a UTF-8 encoding, and `U+0000` ends the text for most clipboard readers. Both don't have "Copy character", so "Copy name" is their default action.

These are example triggers: regex `(?i)u\+([0-9a-f]*)(?:\s.*)?` with completion `U+` for notation mode, prefix `uc ` for a second instance in name mode, prefix `ch ` for a third instance in character mode.

## 10. desktop-entries

The plugin lists and starts the applications from XDG desktop entry files in configured directories.

| Setting | Default | Meaning |
|---|---|---|
| `directories` | required | Directories with `*.desktop` files, in precedence order. |
| `launcher` | none | Launcher argv, one slot per list entry. It starts an entry from its file path instead of its `Exec` (section 10.7). |
| `terminal` | none | Terminal argv, one slot per list entry. It runs the commands of `Terminal=true` entries (section 10.8). Without it, the plugin skips those entries. |

- The plugin reads only the configured directories. It doesn't read the XDG data directories or other system locations.
- Without `launcher`, the plugin spawns the command lines of entries directly. It doesn't use `xdg-open`.

### 10.1 Directories

- The plugin reads every name directly inside each directory that ends in `.desktop` and resolves to a regular file. It follows symbolic links, both for these names and for the configured directories. It doesn't read subdirectories.
- When several directories contain a file with the same name, the plugin uses the file from the first directory in `directories` and ignores the others.
- An entry's path is the absolute path of its directory joined with its file name. The plugin doesn't resolve symbolic links in this path.
- The plugin reads the directories on the first query and caches the entries for the instance's lifetime. A reload therefore rereads them. If a directory is missing or unreadable, the query reports a plugin diagnostic and lists the entries of the other directories. The next query reads all directories again.

### 10.2 Entry files

Files use the Desktop Entry Specification's basic format, with these rules:

- The plugin skips and logs a file that is not valid UTF-8, contains a line other than a blank line, comment, group header or key-value pair, or repeats a key within a group.
- The plugin reads only the `[Desktop Entry]` group and the `[Desktop Action <id>]` groups. It ignores keys that this section doesn't use, such as `NoDisplay`, `OnlyShowIn` or `TryExec`.
- The plugin decodes the escapes `\s`, `\n`, `\t`, `\r` and `\\` in string values.
- The plugin lists an entry when `Type` is `Application` and `Name` and `Exec` are present. It skips `Hidden=true` entries without a log message, and also `Terminal=true` entries while `terminal` is unset. It logs every other skipped entry.
- The lookup of a localized key such as `Name` or `GenericName` uses the instance's preferred languages in order ([`0003-i18n.md`](0003-i18n.md) section 2). For a tag with a region, the plugin checks `Name[ll_CC]`, then `Name[ll]`. For a tag without a region, it checks only `Name[ll]`. It ignores a script subtag, since desktop entry locales don't contain one. Without a match, the unlocalized key applies. Keys with an `@modifier` or an encoding suffix don't match.

### 10.3 Queries and items

- Capture 1 filters per section 2.1 over two fields: the unlocalized `Name`, and the single `Name[...]` value from the localized lookup of section 10.2, if present. The filter doesn't search other `Name[...]` values, other keys or the file name.
- The layout is `list`. Items are in bytewise order by title.
- The key is the file name. The title is the localized `Name`, and the subtitle is the localized `GenericName`, if present.
- Items don't have a completion.

### 10.4 Icon

- The plugin passes the value to the host's `expand path` service (0001 section 10.3). A result that starts with `/` becomes a `file` image.
- A value without `/` is a theme icon name and becomes an `icon` image.
- An empty or missing `Icon` becomes the `icon` image `application-x-executable`, the Icon Naming Specification's name for executables. A relative path has the same result, and the plugin logs it.
- If the theme doesn't contain `application-x-executable`, the item shows the host's fallback image.

### 10.5 Actions

- The first action is "Launch", a `spawn` of the entry's `Exec`, or of the launcher argv when `launcher` is set (section 10.7). Without `launcher`, the plugin skips and logs an entry with an invalid `Exec`. With `launcher`, the entry's own `Exec` must be present but can be invalid.
- Every identifier in the entry's `Actions` list, in list order, adds a `spawn` action from the group `[Desktop Action <id>]`. Its label is that group's localized `Name`, and its argv comes from that group's `Exec`.
- The plugin omits and logs an action if its group is missing, lacks `Name` or `Exec`, or has an invalid `Exec`. The entry itself remains in the list. The plugin also omits and logs identifiers beyond the action limit (0001 section 10.8) minus one slot for "Copy command".
- The last action is "Copy command", a `copy` of the argv of "Launch" as a command line under the rules of section 4.3. When "Launch" has a `cwd`, the command line starts with `cd -- `, the `cwd` quoted under the same rules, and ` && `. A pasted command therefore runs in the same directory as the spawn.
- `Path`, after `~` expansion as in section 10.4, becomes the `cwd` of every action that spawns an `Exec`. With an empty or missing `Path`, `cwd` is unset. For a relative `Path`, the plugin omits and logs those actions. Without `launcher`, it then skips the entry.
- For a `Terminal=true` entry, every action that spawns an `Exec` instead spawns the terminal argv built from it (section 10.8), with the same `cwd`. The "Launch" action of `launcher` doesn't change, since the launcher reads `Terminal` itself.

### 10.6 Command lines

The plugin converts an `Exec` value to argv after it decodes the string escapes of section 10.2. The quoting rules are a superset of the `Exec` key rules in the Desktop Entry Specification. They add the POSIX shell word quoting that GLib and LXQt accept, without shell expansion. Every conforming value results in the same argv as under the specification.

- One or more unquoted spaces, tabs or newlines separate arguments. The parser ignores leading and trailing ones.
- An argument is a sequence of unquoted text, double-quoted spans and single-quoted spans, joined without a separator. `WINEPREFIX="/home/u/.wine"` is one argument, `WINEPREFIX=/home/u/.wine`. A quoted span can be empty, and `""` alone is an empty argument.
- Inside double quotes, `\"`, `` \` ``, `\$` and `\\` represent the escaped character. A backslash before any other character is literal, and so is that character.
- Inside single quotes, every character up to the next `'` is literal, including `\` and `"`. A single-quoted span can't contain `'`.
- Outside quotes, a backslash makes the next character literal, including a space, a quote or another backslash.
- A missing closing quote or a backslash at the end of the value makes the command line invalid.
- Reserved characters such as `~`, `$`, `|`, `;`, `*` or `#` are literal, quoted or unquoted, since a shell doesn't interpret the result.

| `Exec` line in the file | argv |
|---|---|
| `sh -c 'a; b'` | `sh`, `-c`, `a; b` |
| `sh -c "echo \\"x\\""` | `sh`, `-c`, `echo "x"` |
| `env WINEPREFIX="/home/u/.wine" wine C:\\\\a\\\\b.lnk` | `env`, `WINEPREFIX=/home/u/.wine`, `wine`, `C:\a\b.lnk` |
| `prog a\\ b ""` | `prog`, `a b`, the empty argument |

- After unquoting, the plugin expands field codes once in each argument, without rescanning the replacement. Quotes don't protect `%`. `%%` is the only form of a literal `%`.

| Code | Expansion |
|---|---|
| `%%` | `%` |
| `%f`, `%F`, `%u`, `%U` | Removed, since the plugin doesn't pass files or URLs. |
| `%i` | The arguments `--icon` and the raw `Icon` value. Removed when `Icon` is empty or missing. Valid only as a separate argument. |
| `%c` | The item title. |
| `%k` | The entry's path (section 10.1). |
| `%d`, `%D`, `%n`, `%N`, `%v`, `%m` | Removed, since the specification deprecates them. |

- The plugin drops an argument that consists only of removed field codes. It doesn't split replacements into several arguments.
- Any other `%` sequence, a trailing `%`, more than one of `%f`, `%F`, `%u` and `%U`, or an empty program after expansion makes the command line invalid.

### 10.7 Launcher

With `launcher`, the "Launch" action of every entry starts an external launcher, and the launcher interprets the file itself. Desktop actions still spawn their own `Exec`, since launchers can't select one.

- The setting is a list of strings, one argv slot per list entry. The first slot is the program. The plugin passes it to the host's `expand path` service. The other slots are literal.
- A slot other than the first can contain the placeholder `{desktop}`, alone or inside other text, such as `--file={desktop}`. The plugin replaces every occurrence in that slot with the entry's path (section 10.1), once, without rescanning. Without a placeholder, it appends the entry's path as the last argument.
- Other braces are literal. An escape for `{desktop}` doesn't exist.
- An empty list, an empty first slot, `{desktop}` in the first slot, or `{desktop}` in more than one slot fails `create` with a diagnostic.
- The launcher's `spawn` doesn't have a `cwd`, since the launcher reads `Path` itself.
- `launcher` doesn't change which entries the plugin lists. The plugin still skips `Hidden=true` entries, and section 10.8 applies to `Terminal=true` entries.

`launcher: ["gio", "launch", "{desktop}"]` and `launcher: ["dex"]` are example settings. With `["dex"]`, the plugin appends the path.

### 10.8 Terminal

`terminal` runs the commands of `Terminal=true` entries inside a terminal emulator. The plugin doesn't detect a terminal. Without the setting, it skips those entries without a log message, also with `launcher`.

- The setting is a list of strings, one argv slot per list entry. The first slot is the program. The plugin passes it to the host's `expand path` service. The other slots are literal.
- A slot other than the first can be exactly `{argv}`. The plugin replaces that slot with the whole argv of the command line (section 10.6), one slot per argument, without rescanning. Without a placeholder, it appends that argv after the last slot.
- `{argv}` inside other text, such as `--cmd={argv}`, is invalid, since an argv doesn't have a single-string form. Other braces are literal. An escape for `{argv}` doesn't exist.
- An empty list, an empty first slot, `{argv}` in the first slot, more than one `{argv}` slot, or `{argv}` inside other text fails `create` with a diagnostic.
- The terminal argv applies to "Launch" without `launcher` and to every desktop action of the entry. The `spawn` has the entry's `cwd` (section 10.5), and the terminal passes it to the command.
- For an invalid `Exec`, section 10.5 applies as without a terminal.

`terminal: ["foot"]`, `terminal: ["alacritty", "-e"]` and `terminal: ["kitty", "--hold", "{argv}"]` are example settings. For the first two, the plugin appends the command.

The regex `\.(.*)` is an example trigger. The query `.` lists every entry, and `.fire` filters by capture 1.

## 11. status-codes

The plugin lists the status codes of one protocol from a static built-in table. An instance has exactly one protocol.

| Setting | Default | Meaning |
|---|---|---|
| `protocol` | required | `http` or `smtp`, the table of the instance. A missing or other value fails `create`. |

- The `http` table contains every permanent entry of the IANA HTTP Status Code Registry with its registered name. It omits entries marked `(Unused)` (306, 418) and temporary registrations. The name of 510 is `Not Extended`, without the registry's obsolescence remark.
- The `smtp` table contains the reply codes of RFC 5321 section 4.2.3 and the 521 and 556 codes of RFC 7504 with the texts of these RFCs. It omits the leading `<domain>` of 220, 221 and 421 and the parenthesized remarks. An example is `550 Requested action not taken: mailbox unavailable`.
- Capture 1, without leading and trailing ASCII whitespace, is the filter. If it is non-empty and consists only of ASCII digits, it matches entries with a code that starts with it. Otherwise the filter (section 2.1) applies only to the name, and an empty filter lists every entry.
- Items are in ascending code order. The layout is `list`.
- The key and title are the three-digit code. The subtitle is the name. Items don't have an image or a completion.
- The only action, "Copy", is a `copy` of the code, a space and the name, such as `404 Not Found`.

The prefix `http ` is an example trigger for an `http` instance, and the prefix `smtp ` for an `smtp` instance.

## 12. uuid

The plugin generates one UUID (RFC 9562) of the version in the argument. It doesn't have settings.

- Capture 1, without leading and trailing ASCII whitespace, is the argument. `7` and `4` select the version. A default version doesn't exist. Any other non-empty argument doesn't return items.
- An empty or unset argument returns suggestions for the versions in the order `7`, `4`. A suggestion's title is `UUIDv7` or `UUIDv4`. Its completion is the query without trailing whitespace, a space and the version, such as `uuidgen 7`. Suggestions don't have a subtitle or actions.
- Version 7 has the current Unix time in milliseconds in its 48 most significant bits, followed by the version, 12 random bits, the variant bits `10` and 62 random bits. Version 4 is random except for the version and variant bits. Random bits come from the system's nondeterministic source.
- A UUID item's title is the UUID in lowercase 8-4-4-4-12 form, such as `019b1a2c-3d4e-7f01-8a2b-3c4d5e6f7a8b`. It doesn't have a subtitle or an image. Its only action, "Copy", is a `copy` of the title.
- A UUID item's completion is the unchanged current query. Tab therefore re-runs the query (0001 section 7.4) and shows a new UUID.
- The layout is `list`.

The regex `uuidgen(?:\s+(.*))?` with the help completion `uuidgen` is an example trigger.

## 13. Rejected alternatives

- A single random video per activation doesn't provide a selection. The grid shows several videos, and Tab selects new ones.
- Seek and volume controls would duplicate mpv's own key bindings, which work once its window is open.
- Several library roots would make relative paths ambiguous as keys and subtitles.
- A built-in extension list would fix which containers count as videos. The user decides this.
- The `ffmpegthumbnailer` CLI and the `virsh` CLI would require helper processes from a multithreaded host. The `virsh` CLI would also require output parsing.
- Content-derived thumbnail names would require reading the video. Path-derived names don't.
- Connections as `name = command line` strings in settings would require a separate quoting syntax.
- Nested mappings in instance settings would complicate the host schema. A separate file prevents this.
- A free-form connection description isn't necessary, since user and host already identify the target.
- A suffix match on `argv[0]` rejects the `3`-suffixed FreeRDP 3 binaries and accepts unrelated names that end in a client name.
- Masking `/p:` in the copied command would make the pasted command invalid. The connection file already contains the password in plain text.
- Prose descriptions of `NXDOMAIN`, `SERVFAIL` and other response codes would differ from the codes that DNS tools print and users search for.
- Presentation format in `dns` titles adds quotes and split strings, which corrupt pasted TXT values. The zone line action provides the exact form.
- Copying punycode by default in `dns` would be inconsistent, since "Copy" copies the title in every plugin. "Copy as punycode" covers configurations that reject Unicode.
- A second Unicode library such as libidn2 for `dns` isn't necessary, since `unicode` and `mpv` already use ICU.
- Appending resolver search domains in `dns` would make the answer depend on the current network.
- A booting state in `virsh` isn't available from libvirt, which reports a started domain as running immediately. Only a guest agent can detect the end of the boot.
- A shutting-down state in `virsh` isn't available from libvirt, which reports a domain as running after a shutdown request. Tracking the plugin's own requests would omit requests from other clients and the guest.
- An autostart toggle in `virsh` isn't necessary. The subtitle shows the flag.
- Fetching secrets at query time would load secrets into memory on every keystroke.
- Skipping a username equal to the label's name by default could hide a real username. Only the user can decide this.
- The DH Secret Service session adds a crypto dependency to protect a bus that only the user's own processes can read.
- Implicit multiplication in `calc` (`2pi`) makes `2e5` ambiguous between an exponent and a product with `e`.
- Hardware binary floating point in `calc` can't represent most decimal inputs exactly, so results like `0.1+0.2` are incorrect.
- libqalculate for `calc` wraps the same arbitrary-precision libraries, depends on libxml2 and adds unwanted optional network features.
- Limiting `calc` to exact operations would exclude roots, logarithms, trigonometry and the constants.
- Rounded decimals as the only form of non-terminating `calc` results would cause further calculations after Tab to use the rounded value.
- A separate unit conversion plugin would require the `calc` parser, values and formatting in a shared library.
- Arithmetic on units (`3 m * 2 m`) would require a unit algebra for dimensional analysis. One unit for the whole result is sufficient for conversion.
- `in` as a conversion keyword conflicts with the inch symbol.
- Currency conversion requires exchange rates from the network.
- `KB` is ambiguous between 1000 and 1024 bytes. The lengths of months and years vary.
- A build-time name table in `unicode` would duplicate the data of the system's Unicode library and require a generator and separate updates.
- Detecting `unicode` name searches from the capture alone is ambiguous, since a filter such as `face` is valid hex.
- Code point labels in `unicode` name mode aren't useful search fields, since a label contains only a kind and the notation.
- The character as the `unicode` subtitle would be less readable than a `text` image at icon size, particularly for small marks and punctuation.
- Looking up only the first code point in `unicode` character mode would hide the modifiers and joiners of a pasted sequence.
- Grouping `unicode` character mode items per grapheme cluster isn't possible, since sections don't support item groups.
- Names for named sequences and emoji sequences in `unicode` aren't available in ICU4C. A separate table would require a generator and separate updates.
- Trimming spaces in `unicode` character mode would prevent a lookup of `U+0020`.
- A `.<file name>` completion for desktop entries could fail to match its own entry, since the filter reads only `Name` values.
- Launching desktop entries through `xdg-open` opens a file by its MIME type. Many desktops associate this type with a text editor.
- A default launcher would make the started program depend on the desktop environment. Desktop actions would still require the plugin's own `Exec` handling.
- Detecting the terminal for `Terminal=true` entries from the desktop environment, `$TERMINAL` or `xdg-terminal-exec` would have a different result on every desktop. A configured argv is explicit.
- Running `Exec` through `sh -c` would prevent the detection of a missing program before the spawn, and field code replacements would require shell quoting.
- The Desktop Entry Specification's strict quoting rejects Wine entries and single-quoted `sh -c` scripts, which GLib and LXQt start.
- Expanding `~` and environment variables in `Exec` arguments, as LXQt does for a fixed set of names, isn't portable. GLib doesn't expand them, so entries that depend on this fail on GNOME.
- `418 I'm a teapot` in the `status-codes` HTTP table isn't a defined status code. HTTP only reserves the code to prevent reuse.
- Several protocols per `status-codes` instance would require a protocol marker on every item, since codes such as 250 or 550 have different meanings in HTTP and SMTP.
- A default `protocol` would list HTTP codes for any trigger without an explicit setting in the configuration.
- SMTP enhanced status codes (RFC 3463) have the form `class.subject.detail` and would require a separate filter rule. The three-digit reply codes use the same rules as HTTP.
