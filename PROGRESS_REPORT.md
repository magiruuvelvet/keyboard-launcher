# Progress report

Last updated 2026-12-20.

This report tracks where the implementation stands relative to the plan. It is updated as items land, following these rules.

- The status paragraph is rewritten on every update and stays under 80 words. It states the last landed item, the next item, the plan revision and the test count, plus at most one open caveat. It never recounts plan revisions or landed items, because the changelog and the checked-off items already hold them.
- TODO items are keyword based, never full sentences.
- A finished item is checked off without adding anything. If what landed differs from the item, the item is rewritten at its current length.
- Unchecked items are rewritten as the implementation materializes and upcoming work becomes concrete.
- The changelog keeps only entries with a clear justification, such as deviations from the plan, technology changes or hard problems that got solved. Routine progress stays out of it. An entry stays under 80 words, preferably 30 to 50, and states the decision and its reason rather than the investigation. Entries are dated bullets in reverse chronological order with a blank line between consecutive entries. New entries go at the top.

## Status

Last landed: `calc` `help_prefix`. Next: host diagnostics as message templates. Plans: 0001 at spec revision 58, impl 41; 0002 at 47, impl 25; jmdict at 1; 0003 at 4, catalogs a draft; 0004 a draft at 2; 0005 at 10, done; 0006 at 3, done; 0007 at 2, done. The suite has 286 tests, plus 10 opt-in `[virsh]` tests. `mpv`, `freerdp`, `pass`, `virsh` and `dns` are untested against a real player, client, Secret Service, libvirt daemon or answering resolver.

## References

- [`docs/plans/0001-initial.md`](docs/plans/0001-initial.md) is the initial plan's specification, referred to as 0001 below.
- [`docs/plans/0001-initial-impl.md`](docs/plans/0001-initial-impl.md) is its implementation part.
- [`docs/plans/0002-bundled-plugins.md`](docs/plans/0002-bundled-plugins.md) specifies the bundled plugins, referred to as 0002 below; [`0002-bundled-plugins-impl.md`](docs/plans/0002-bundled-plugins-impl.md) is its implementation part.
- [`docs/plans/0003-i18n.md`](docs/plans/0003-i18n.md) specifies internationalization, referred to as 0003 below. Its catalogs are a draft until the catalog format is chosen.
- [`docs/plans/0004-resize-flash.md`](docs/plans/0004-resize-flash.md) covers the window flashing while typing, referred to as 0004 below; [`0004-resize-flash-impl.md`](docs/plans/0004-resize-flash-impl.md) is its implementation part. It is a low-priority draft until investigated.
- [`docs/plans/0005-totp.md`](docs/plans/0005-totp.md) specifies the `totp` plugin and its command line tool, referred to as 0005 below.
- [`docs/plans/0006-privileged-plugins.md`](docs/plans/0006-privileged-plugins.md) specifies privileged plugins, compiled-in sources outside the plugin ABI, referred to as 0006 below.
- [`docs/plans/0007-builtin.md`](docs/plans/0007-builtin.md) specifies the single `builtin` source, replacing 0001 section 9, referred to as 0007 below.
- [`docs/plans/jmdict-plugin.md`](docs/plans/jmdict-plugin.md) specifies the `jmdict` plugin, referred to as jmdict below.

## TODO

The order is the intended implementation order and may be resorted.

1. [x] Build: Qt 6.9, QML module, PCRE2, rapidyaml
2. [x] Config: `interface.backend`, xcb default on Linux and BSD
3. [x] Plugin ABI header
4. [x] Paths, log, env snapshot
5. [x] Config: guarded parse, conversion, validation, UTF-8 check
6. [x] Triggers: prefix, regex, captures, regex diagnostics
7. [x] Plugin loader, ABI version check, descriptor check
8. [x] Instance workers, task deque, host services
9. [x] Results: staging, cap, item validation, plugin diagnostics
10. [x] Host: routing, generations, wake fd, drain, host diagnostics
11. [x] Selection: modes, navigation, diagnostic rows skipped
12. [x] Singleton lock, IPC thread, multi-line reply, client, role dispatch, xcb override
13. [x] Activation, invoke results, spawn, open, copy, sensitive copy
14. [x] Builtin quit, reload, help; reload flow, degraded start
15. [x] UI: window, placement, activation, focus loss, ESC closes the window
16. [x] UI: theme, result model, diagnostic rows, QML delegates, footer hints, footer full-text block, query binder, window shadow, height follows content
17. [x] UI: key filter navigation and Enter, Tab, Alt tap, Ctrl+U, action menu popup window, key and placement tests
18. [x] UI: image cache and provider, fallback glyph, aspect-preserving fit, visibility hints
19. [x] UI: hover selects, left click runs the default action, right click and Menu key open the action menu, menu hover and click, outside press consumed, `mouse.middle_click_paste` and `mouse.pointer_events` config bools, clicks on diagnostic rows ignored
20. [x] QML source rules test
21. [x] Core: platform `open` handler, Linux and BSD `xdg-open`
22. [x] ABI: capture set flags
23. [x] ABI: YAML parse, read and free services, shared rule pass with config
24. [x] ABI: translate service, stub lookup, named placeholders, one/other plurals, window texts except host diagnostic bodies through it
25. [ ] i18n: host diagnostics as message templates, rendered when shown
26. [x] ABI: `filter match` service
27. [x] ABI: image kinds, `text` images drawn in the icon slot
28. [x] ABI: `expand path` service
29. [x] ABI: diagnostics from `invoke` held, shown on keep results
30. [x] Plugins: unicode, ICU, name mode
31. [x] CLI: `--print-example-config`, per-plugin snippets
32. [x] Config: regex trigger `completion` for help entries
33. [x] Plugins: mpv, `KBD_LAUNCHER_MPV_THUMBNAILS`, `order` setting, ICU collation
34. [x] Plugins: desktop entries, `setting count` service
35. [x] 0002 plugins: freerdp, YAML connection file, `icon` setting, copy command
36. [x] 0002 plugins: calc, GMP, MPFR, `KBD_LAUNCHER_PLUGIN_CALC`, unit table, bases
37. [x] 0002 plugins: dns, c-ares, `KBD_LAUNCHER_PLUGIN_DNS`, response code items, follow-up lookups, zone lines, `icon` setting, `KBD_LAUNCHER_DNS_ICU` IDN, `IDN` pseudo-type
38. [x] 0002 plugins: pass, libsecret, `KBD_LAUNCHER_PLUGIN_PASS`, shared image setting reader
39. [x] 0002 plugins: status-codes, `protocol` setting, static IANA HTTP table, RFC 5321 SMTP table
40. [x] 0002 plugins: uuid, UUIDv7 and UUIDv4 by argument, version suggestions, Tab regenerates
41. [ ] 0004: resize flash while typing (low priority)
42. [x] 0003: `language` key, Qt-detected languages, `language` host service
43. [x] UI: scroll indicator, shown while the result area overflows, no pointer input
44. [x] 0002 plugins: virsh, libvirt, `KBD_LAUNCHER_PLUGIN_VIRSH`, test driver tests
45. [x] ABI: `prompt` action kind, `submit` entry, UI prompt mode, input wiping
46. [x] 0005 plugins: totp, libsodium, `KBD_LAUNCHER_PLUGIN_TOTP`, in-tree SHA-1, database format, otpauth URIs, Steam format, lock deadline
47. [x] 0005: `kbd-launcher-totp`, echo-off input, `--passphrase-fd`, `--secret-fd`, lock file, `icons` directory copies
48. [x] 0005 plugins: totp `obsolete` flag, `--obsolete` and `--no-obsolete`, `hide_obsolete` setting
49. [x] 0006: privileged plugins, root claims, settings trees, config-time validation, direct host calls, static plugin table
50. [x] 0007: single `builtin` source, `src/builtins/`, `commands` setting, aliases
51. [x] 0002 plugins: unicode character mode, one item per code point
52. [ ] ABI: `kbl_image`, `buffer` and `svg` image kinds, image payload quota
53. [x] Plugins: mpv status mode `list` layout, playlist items, Jump to, entry thumbnails below `root`, Next and Previous items
54. [x] Config: `window.hide_on_focus_loss` bool
55. [x] UI: grid completion in the footer's Tab hint, middle elision, "re-run" label on grid and list items
56. [x] ABI: item flags, `KBL_ITEM_HIGHLIGHT`, `show_highlights` instance key, accent strip in the list row margin at the window edge, grid cell accent border
57. [x] Plugins: mpv highlight on the current playlist entry, `show_highlights` in the example snippet
58. [x] ABI: `filter rank` service, whole-word and word-prefix counts; unicode name mode ranked
59. [x] Core: required ICU, Unicode case folding, `White_Space` terms, Unicode word boundaries
60. [x] drop `KBD_LAUNCHER_PLUGIN_UNICODE`, `KBD_LAUNCHER_DNS_ICU`, `KBD_LAUNCHER_MPV_ICU`; required `icu-i18n`
61. [ ] jmdict: JMdict and KANJIDIC2 index, cache, languages, deinflection, code filters, help and kanji items; remove `kiten`
62. [x] Config: `window.hide_on_focus_loss_delay_ms`, focus regained cancels the hide
63. [x] 0002 plugins: calc `help_prefix`, help items for functions and constants

## Changelog

- 2026-12-20: An opt-in `window.hide_on_focus_loss_delay_ms` lets the window stay unfocused that long before focus loss hides it, and regaining focus cancels the hide. Some window managers briefly hand focus to an input method window when a composition ends. Telling such windows apart would need X11 queries per input method and nothing on Wayland.

- 2026-12-20: The `dns` IDN item completes to the query with its converted name, which makes Tab toggle a name between Unicode and punycode. Comparing both forms otherwise meant retyping or pasting the name. An unchanged name gets no completion, since re-running a local conversion shows the same item.

- 2026-12-20: `icu-i18n` is required next to `icu-uc`, and `KBD_LAUNCHER_MPV_ICU` is gone, which makes `mpv`'s `collate` order always available. Distributions ship both libraries in one package, and `icu-i18n` requires `icu-uc`, so once core required ICU the option only ever came out ON.

- 2026-12-19: Core requires ICU. The filter services fold case per Unicode, split terms on Unicode whitespace and count Unicode punctuation as word boundaries. ASCII-only rules missed localized text such as Russian glosses and the U+3000 space input methods type. `unicode` and `dns` IDN lose their build options.

- 2026-12-19: A `jmdict` plugin reading JMdict and KANJIDIC2 directly will replace the libkiten-based `kiten`. libkiten can't cancel, keeps process-wide state, pulls in Qt and KDE Frameworks and matches only prefixes. Deinflection uses own rules tagged with JMdict word classes, since XJDIC's `vconj` carries none.

- 2026-12-19: `unicode` name mode sorts matches by whole-word and word-prefix counts from a new `filter rank` host service before applying the item cap, instead of pushing in code point order. Substring hits filled the cap first, such as `START OF HEADING` ahead of `COMMERCIAL AT` for `at`. Every query now scans all names, which costs about 3 ms.

- 2026-12-19: A highlighted list row's accent bar fills the row margin at the window's left edge instead of sitting on the row's background. Inside the row, it floated beside the content with a gap to the selection background, while filling the margin lines it up with that background.

- 2026-12-18: Items gain a highlight flag, shown as an accent bar on list rows and an accent border on grid cells, and only for instances whose new `show_highlights` key is true. `mpv` marks the current playlist entry, which otherwise differed from its neighbors only by its icon. The user decides per instance whether emphasis is shown at all, not the plugin.

- 2026-12-17: `mpv` status mode became a `list` of the status item, Next and Previous items where the current entry has that neighbor, and one item per playlist entry, read through `get_property playlist`. It no longer appends search results, which were noise for the status words. While mpv switches entries, the status title shows the current entry, because `media-title` can still describe the one being left.

- 2026-12-17: Image references gain `buffer` (straight-alpha `RGBA8`, up to 1024 pixels per side) and `svg` (raw XML) kinds in a `kbl_image` struct, reversing the rejection of in-memory images. Plugins producing pixels or SVG in memory had to round-trip through files. A 64 MiB quota per instance and generation bounds the host's copies, and SVG validity stays with the UI toolkit.

- 2026-12-17: Elided titles and subtitles show whole in a footer block above the key legend instead of a popup below the item, which covered the next row. The block grows the window, which resizes it while navigating (0004), and takes its room from the result area only at the height cap. An overlay hid rows, and shrinking the result view made them jump. The popup's code stays in the tree, disabled.

- 2026-12-17: An invalid configuration at startup still selects its `interface.backend` when that key is valid. The degraded start had fallen back to the default `xcb` and ignored `auto`. A host without Qt's xcb platform then failed before it could show the errors that explain the fallback.

- 2026-12-17: `builtin.quit`, `builtin.reload` and `builtin.help` became one `builtin` source whose `commands` setting lists the enabled commands with optional aliases. It takes only `any` triggers and routes by alias itself, exact for quit and reload, a prefix for help. One instance per command had cost a section and trigger each and tied item order to the instance list.

- 2026-12-17: The CMake option `KBD_LAUNCHER_X11` became the `interface.backend` configuration key, `auto` or `xcb`, read once at startup. One binary now serves native Wayland and XWayland. Linux and the BSDs keep `xcb` as the default. Without Qt's xcb platform plugin, `xcb` fails at startup instead of at configure time.

- 2026-12-17: `builtin.quit`, `builtin.reload` and `builtin.help` became one privileged plugin claiming the root `builtin` ahead of the single `builtin` source, since the builtin table was what privileged plugins replace. Settings keys on them are now configuration errors, and help's prefix-only rule moved from core into that plugin's validation. Test fixtures load as static plugins under plain base names.

- 2026-12-16: The `totp` database format moved to version 2, which adds a `u32` flags field to every entry. Version 1 had no room for per-entry attributes such as hiding obsolete entries. Readers accept both versions, writes produce only version 2, and unknown flag bits refuse the file instead of being dropped by the next rewrite.

- 2026-12-16: `kbd-launcher-totp --icon` with a value containing `/` acts as `--file`. A path given to `--icon` was stored verbatim as an icon name, absolute and outside the `icons` directory. The plugins' `icon` settings already read `/` as a path.

- 2026-12-16: `kbd-launcher-totp add` gains `--secret-fd`, and `--passphrase-fd` moved before the command. Secrets came only from `/dev/tty`, which left scripted imports no input at all. Descriptor reads take one line each in a fixed order, which lets a single descriptor carry the passphrase and the secret.

- 2026-12-16: `http-status` became `status-codes` with a required `protocol` setting, `http` or `smtp`, one per instance. SMTP reply codes share the filter, items and copy format, which a second plugin would have duplicated. Codes like 550 mean different things per protocol, which rules out a mixed list.

- 2026-12-16: An opt-in `clipboard.copy_hide_delay_ms` keeps the window mapped for that many milliseconds after a copy. Shitty workaround for broken XWayland bridges.

- 2026-12-15: The `totp` database defaults to `totp.kltotp` in the config directory instead of below `XDG_DATA_HOME`. Core resolves no data directory, and reading the environment from a plugin would bypass the paths the host decided on.

- 2026-12-15: `totp` copy actions that find the plugin locked or the entry gone return "keep results" instead of "keep shown". Diagnostics reported during invoke show only with keep results, so the specified reason would have been dropped.

- 2026-12-15: The `totp` key lifetime counts suspended time. The monotonic clock stands still during suspend on Linux, which would have kept the key for hours after a lid close. The lock thread checks the wall clock as well, at least every 5 seconds.

- 2026-12-15: An opt-in `KBD_LAUNCHER_NONDUMPABLE` makes the process non-dumpable and untraceable through `prctl` on Linux and `procctl` on FreeBSD, instead of locking secret buffers in memory. Qt's text input keeps unlockable copies of prompt input, which only a process-wide switch covers. Other BSDs have no such switch, and `RLIMIT_CORE` would pass on to spawned processes. The option therefore fails the configure step there.

- 2026-12-14: `dns` gains an `IDN` pseudo-type that converts a name between Unicode and punycode locally, titled with the converted form. Record items convert only names inside record data, which real zones rarely hold in punycode, so the conversion was otherwise out of reach.

- 2026-12-14: `pass` links with `-z nodelete` and stays loaded across reloads. Unloading it on glibc took libsecret along while GObject kept its types registered. The next load then failed to register them again, which left the service unavailable or hung the host. Non-ELF systems fail the configure step for the plugin.

- 2026-12-14: `pass` gains an opt-in `username_skip_label_name` setting. KWallet has no usernames and fills the username attributes with the last component of the label, which repeated the title as a subtitle. Skipping by default would hide real usernames that happen to equal an entry's name.

- 2026-12-14: `pass` runs every libsecret call under a private thread-default GLib main context and opens the service per query and per invoke. Proxies otherwise subscribe to signals on the global default context, which Qt's GLib event dispatcher iterates on the GUI thread while the worker uses the same non-thread-safe objects.

- 2026-12-14: `mpv` gains an `order` setting: `bytewise` by default, `filesystem` for the directory walk order the former Albert plugin showed, and `collate` through ICU with numeric digit runs, one path component at a time. The collation comes from a BCP 47 tag, never the process locale, and ICU is optional through `KBD_LAUNCHER_MPV_ICU`. Natural sorting was dropped, since collation covers it.

- 2026-12-14: The ABI gains a `setting count` service, and a null setting is now absent instead of an empty list. `desktop-entries` must refuse `launcher: []` and `terminal: []`, which the `setting` service couldn't tell from an unset key.

- 2026-12-14: Plugin diagnostics reported during `invoke` are held and shown when results are kept, instead of being lost with the canceled generation. A failed lazy action, such as `pass` fetching a secret, otherwise had no way to tell the user why, short of re-running the query.

- 2026-12-14: `pass` will use libsecret, linked dynamically, for all Secret Service work. A client written over libdbus-1 would be large and untested against the prompt behavior of the various services. GLib therefore becomes a direct dependency of the plugin, released through scope guards instead of `g_autoptr`, which relies on a GNU extension.

- 2026-12-14: Language selection is fixed. The host takes the preferred languages Qt derives from the session, or the single tag of the new `language` key, whose default `auto` keeps the example configuration showing every top-level key. Plugins read the list through a `language` host service, and `desktop-entries` uses it for `Name` and `GenericName` right away, while catalogs remain undecided.

- 2026-12-14: `desktop-entries` gains an optional `terminal` argv that runs `Terminal=true` entries, with the command's argv in a `{argv}` slot or appended. Detecting a terminal per desktop environment or through `$TERMINAL` was dropped, as each desktop answers differently. Without the setting, those entries stay skipped.

- 2026-12-14: `desktop-entries` tokenizes `Exec` with POSIX shell word quoting on top of the Desktop Entry Specification's rules: single quotes, a backslash outside quotes and quoted spans joined within a word. The strict rules refused Wine entries and single-quoted `sh -c` scripts, which GLib and LXQt start. No shell runs, since a missing program would then only show up as exit status 127 after spawning.

- 2026-12-13: `mpv` thumbnails are JPEG at quality 8 instead of PNG. Lossless video frames made the persistent thumbnail directory grow quickly. Existing `.png` thumbnails are no longer read and are left for manual deletion, since a one-time sweep isn't worth permanent code.

- 2026-12-13: `invoke` gains a "keep results" disposition next to "keep shown", and `mpv`'s Add to playlist returns it. The re-run replaced the random picks and scrolled the view back to the top. Activation still cancels the generation so a running query stops, and keeping results reopens it for images and diagnostics, repeating the last visibility hint. Toggle pause keeps re-running, since its status title has to change.

- 2026-12-13: Tab on a completion equal to the query re-runs it as a new generation. `mpv` random picks and `uuid` complete to the unchanged query instead of toggling a trailing space, which flickered the query text and relied on the host ignoring an unchanged `set_query`. Only Tab re-runs, typing and `set_query` actions stay as they were.

- 2026-12-13: The default `window.max_height` grew from 560 to 640. At 560, the third grid row of a section lost its titles, which hit every grid layout, `mpv`'s random picks included. Three rows with their header need about 605 pixels, and the rest leaves room for taller fonts.

- 2026-12-13: `calc` converts its result between units of a fixed set, listing every unit of the kind or one `to` target, plus integer bases. A separate plugin would have needed calc's parser and exact values moved into a shared library. All factors are exact definitions, which keeps conversions exact on GMP rationals.

- 2026-12-13: `calc` computes with GMP rationals and falls back to 256-bit MPFR only for irrational results. Binary64 can't represent most decimal inputs, which broke results like `0.1+0.2`. Non-terminating rationals show as fractions with a rounded decimal subtitle. libqalculate was dropped, as it wraps the same libraries but pulls in libxml2 and network features.

- 2026-12-13: The bundled-plugin filter rule became the `filter match` host service instead of a helper header. Out-of-tree plugins get only the ABI header and would otherwise repeat the rule. `unicode` gains a `mode: name` setting for a second instance that searches names and control aliases. At about 3 ms for a full ICU name scan, it needs no name table.

- 2026-12-13: `unicode` writes code point labels itself and takes only the Name property from ICU. ICU's extended names spell labels unlike the Unicode Standard, such as `<lead surrogate-D800>` and `<unassigned-0378>`. ICU is optional through `KBD_LAUNCHER_PLUGIN_UNICODE`, whose `AUTO` builds the plugin only where pkg-config finds `icu-uc`.

- 2026-12-13: `desktop-entries` gains an optional `launcher` argv that starts "Launch" from the entry's path, with a `{desktop}` placeholder or the path appended. The own `Exec` handling stays the default and keeps serving desktop actions, which launchers such as `gio launch` can't select. `xdg-open` stays out, since it opens a desktop file by MIME type.

- 2026-12-13: The ABI gains an `expand path` service that resolves a leading `~` and leaves everything else unchanged. Plugins would otherwise each query the home directory and repeat the `~` rules. Its output uses the translate service's buffer contract.

- 2026-12-13: `desktop-entries` reads a list of directories, the first one winning per file name, and its items carry no completion. The filter reads only `Name` keys, which a file name completion need not match. `Terminal=true` entries are skipped rather than wrapped in a guessed terminal, and an absolute `Path` becomes the spawn's working directory.

- 2026-12-10: Image references carry an explicit kind (file, icon, text), and the ABI version stays 1 until v1. The `unicode` plugin shows its character in the icon slot, and a prefix inside the image string would collide with icon names containing `:`. Control aliases come from a small static table, since ICU carries only correction aliases.

- 2026-12-10: The `mpv` plugin absorbs `video-random` and the video files example. It searches one root on an `any` trigger, draws a grid of random picks behind a configurable prefix and keeps only a pause toggle. Three plugins would have duplicated scan, filter and thumbnails. Thumbnails use libffmpegthumbnailer behind a build option, since a helper process from the multithreaded host is out.

- 2026-12-10: Host diagnostic bodies stay formatted source-language strings for now and get their own item. Translating them means storing about 60 messages across config, loader and host as templates with arguments, which would have buried the translate service in one large change. The problems header already goes through the lookup.

- 2026-12-10: A plugin YAML document is a copy of the parsed tree with its own string pool, not the parser's arena kept alive. Host strings need a NUL terminator, which rapidyaml's in-place scalars lack. Children sit next to each other, so a single node read gives kind, line, key, scalar and child range.

- 2026-12-10: The translate service lands before the catalog format is chosen, with a lookup that always falls back to the source text. Plugins then use their final interface from the start instead of being retrofitted. Placeholders are named, and source texts carry only one and other plural forms.

- 2026-12-10: The host parses YAML for plugins as a read-only tree under the configuration's rules. freerdp and later plugins read their own files, and one guarded parser in core avoids a parser per plugin and repeated duplicate key and UTF-8 checks.

- 2026-12-10: Captures carry a set flag. An unset regex group arrived as an empty string, which plugins couldn't tell apart from a group that matched nothing.

- 2026-12-10: Mouse support goes beyond a single click. A right click opens the action menu at the pointer, matching the context menu habit, the Menu key toggles it like an Alt tap, and hovering selects items and menu entries. Middle-click paste of the primary selection is opt-in through `mouse.middle_click_paste`.

- 2026-12-10: Grid images are fitted whole instead of cropped to 16:9, and raster images are never scaled above their own size. A 332x38 logo kept only an upscaled sliver of its middle.

- 2026-12-10: The wheel scrolls through the event filter by whole lines per notch, and the result view takes no pointer input itself. Qt Quick's own wheel handling animated each notch into a slow flick, which also broke the no-animation rule.

- 2026-12-10: Icon theme images are looked up on the main thread, only file images decode on a thread pool. `QIcon` is GUI thread only, and theme lookups are cached and cheap. A reload drops every decoded image, which is how changed files get picked up.

- 2026-12-09: The window is sized only while shown and on show, never while hidden. On xcb, the resize that followed the hide after an activation raced with the window manager releasing the window, and the next show mapped it at its old size.

- 2026-12-09: `builtin.help` accepts only prefix triggers, and its items gain a "Copy name" action. Under `any`, help listed every instance for every query. Copy name is also the default action of instances without a prefix, which before had none.

- 2026-12-09: The action menu is a `Qt::Popup` window instead of an overlay inside the result area, and may extend past the frame. An overlay can't fit below its item in a window with one or two rows. On xcb the popup is override-redirect without a grab, so focus and activation stay with the launcher.

- 2026-12-09: The host no longer links libxcb to send its own `_NET_ACTIVE_WINDOW`. Qt's xcb platform already sends it from `requestActivate`. The extra request was redundant. Forcing the xcb platform stays.

- 2026-12-06: Builtins reach the host through core calls on their instance token instead of a control table passed to `create`. A quit or reload request travels back with the invoke result and runs on the main thread, and help reads a mutex-guarded catalog, since create failures arrive after the load.

- 2026-12-06: The IPC `reload` reply waits for every new instance's `create` outcome without blocking the main thread. Only then can it carry create failures, as the spec requires.

- 2026-12-03: Spawn searches the child environment's `PATH`, skipping relative elements, and refuses a relative `cwd`. Otherwise what starts would depend on the host's own working directory, which nobody configures.

- 2026-12-03: The IPC thread serves one connection at a time with a single reply slot instead of a command queue. Commands run in arrival order on the main thread either way, and one slot leaves no queue to drain at shutdown. The host owns the server and the shown state, and hiding clears the query.

- 2026-12-03: "Nearest item" when crossing sections means the last item going up and the first going down, and a shorter last grid row clamps to its last cell. The host owns the selection, because activation needs it in core and only the host sees every generation start.

- 2026-12-03: Tree removal takes a base directory and refuses anything not strictly inside it after resolving symlinks, and it no longer crosses filesystems. The host passes the temporary root, which rules out home, the XDG directories and `/` even if a caller computes a wrong path.

- 2026-12-03: A new generation clears every instance's section at once instead of keeping the old results until the new ones arrive. Keeping them would need a query-returned event and stale-item handling for activation.

- 2026-12-03: A failed `create` gets no `destroy` call, and `destroy` discards queued `query` and `visible` calls. Otherwise a plugin would be called without state, or for generations that can no longer show anything.
