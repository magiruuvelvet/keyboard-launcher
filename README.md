# keyboard-launcher

keyboard-launcher (working title) is a keyboard-driven launcher for desktops. All functionality comes from plugins.

> This application is still a work-in-progress, but is stable enough for daily use already.
>
> **Disclaimer:**
> The public plugin ABI isn't stable yet and is subject to change without prior notice.

Random screenshots can be found in [docs/screenshots/](./docs/screenshots/). Some of the screenshots were made with mock plugins for showcasing purposes only.

> **Motivation:**
> This application is a personal experiment and field test to develop a non-trivial C++ application fully with LLM assistance and almost no hand-written code, but strong and constant supervision and intervention. See [MOTIVATION.md](./MOTIVATION.md) for the full story.

## Features

- single host process with IPC interface (invokable from the CLI)
- key bindings left to the window manager or compositor, no global shortcuts (use the IPC `toggle` command)
- YAML configuration, reload without restart, errors shown in the UI
- plugin instances selected by `prefix`, `regex` (PCRE2) or `any` triggers
- one section per instance, list or grid layout
- Tab completion, action menu per item
- basic mouse support, hover selection, opt-in middle-click paste, can be turned off
- images from the icon theme, image files or a character glyph
- plugin diagnostics shown inline
- plugins as shared libraries behind a C ABI
- programs start fully detached without becoming a child process of the host

## Requirements

- C++20 compiler
- CMake 3.31+ (compatible with CMake 4.1)
- Qt 6.9+ for the UI
- ICU (`icu-uc`, `icu-i18n`) for Unicode support
- for optional bundled plugin dependencies see "Build options" below

**Note:** there is currently no CMake install target.

## Configuration

`keyboard-launcher --print-example-config` prints an example configuration with an instance snippet for every plugin that is built. An instance passes the plugin settings below under its `settings` key.

## X11 mode under Wayland

The configuration key `interface.backend` takes `auto` (Qt decides) or `xcb`, which forces the `xcb` platform in Qt (`QT_QPA_PLATFORM`). It defaults to `xcb` on Linux and the \*BSD family and to `auto` elsewhere, and is read only at startup, not on IPC `reload`. With `xcb`, the keyboard launcher itself becomes a X11 client, while programs started with it inherit your environments `QT_QPA_PLATFORM` (including an unset variable). In other words: Qt programs started with the launcher use Wayland instead of being forced onto X11. This is only a hack to bypass certain Wayland protocol restrictions until Wayland becomes sane (hopefully).

On native Wayland the keyboard launcher can't position itself on the screen, nor can it activate (focus) itself. Depending on your compositor it will open on nonsensical screen positions and/or experience auto-focus issues when using the IPC `toggle` and `show` commands. Suggestions to improve this situation are welcome.

## Bundled plugins

### builtin

Offers the commands `help`, `quit` and `reload`. An instance accepts only `any` triggers and matches the query against each command's alias itself: `quit` quits the host and `reload` reloads the configuration when the query equals their alias, while `help` lists the configured instances when the query starts with its alias and filters them by the rest.

| Setting | Default | Meaning |
|---|---|---|
| `commands` | empty | Enabled commands in order, each a mapping with `command` (`help`, `quit` or `reload`) and an optional `alias`, which defaults to the command name. |

### calc

Evaluates the whole query as an arithmetic expression, exact where possible, and converts the result between units or into another integer base.

| Setting | Default | Meaning |
|---|---|---|
| `help_prefix` | none | Query prefix that lists the functions and constants, the rest of the query filtering them. The instance needs a trigger that routes the prefix to it. |

### desktop-entries

Lists and starts the applications of the desktop entry files in the configured directories.

| Setting | Default | Meaning |
|---|---|---|
| `directories` | required | Directories of `*.desktop` files, the first one winning per file name. |
| `launcher` | none | Launcher argv that starts an entry from its file, with a `{desktop}` placeholder or the path appended. Without it, the `Exec` line is parsed and executed by the host. |
| `terminal` | none | Terminal argv for `Terminal=true` entries, with an `{argv}` slot or the command appended. Without it, those entries are skipped. |

### dns

Looks up DNS records with `dns <type> <domain>` and suggests the record types. The `IDN` pseudo-type converts a name between Unicode and punycode without a lookup, and Tab swaps the converted name into the query.

| Setting | Default | Meaning |
|---|---|---|
| `debounce_ms` | 300 | Wait before a lookup starts. |
| `timeout_ms` | 2000 | Deadline for one lookup, retries included. |
| `icon` | `internet-services` | Image of every item, an icon theme name or a path. |

### freerdp

Starts FreeRDP connections from a YAML file and copies their command lines.

| Setting | Default | Meaning |
|---|---|---|
| `file` | required | Connection file, a `connections` list of entries with a `name` and an `argv` that starts with a FreeRDP client. |
| `icon` | `preferences-desktop-remote-desktop` | Image of every item, an icon theme name or a path. |

### jmdict

Looks up Japanese words in [JMdict](https://www.edrdg.org/dokuwiki/doku.php?id=wiki_index.php_jmdict-edict_dictionary_project) by spelling, reading or meaning, and kanji in [KANJIDIC2](https://www.edrdg.org/dokuwiki/doku.php?id=wiki_index.php_kanjidic_project). A query with an inflected verb or adjective also matches the dictionary form. A group of JMdict codes such as `(v1,P)` filters the words. The trigger without a query lists the codes.

Download JMdict from <https://www.edrdg.org/pub/Nihongo/JMdict.gz> and KANJIDIC2 from <https://www.edrdg.org/kanjidic/kanjidic2.xml.gz>. The plugin reads both files compressed or decompressed. Both files are [licensed](https://www.edrdg.org/edrdg/licence.html) by the [Electronic Dictionary Research and Development Group](https://www.edrdg.org/) under CC BY-SA 4.0.

The plugin caches the index of each file in the private directory of the instance and rebuilds the index when the file changes.

| Setting | Default | Meaning |
|---|---|---|
| `jmdict` | none | Path to `JMdict.gz` or the decompressed XML. |
| `kanjidic` | none | Path to `kanjidic2.xml.gz` or the decompressed XML. |
| `languages` | preferred languages | BCP 47 tags in order of preference. They select the language of the word glosses and kanji meanings. English is always the last fallback. |
| `icon` | `accessories-dictionary` | Image of word items, an icon theme name or a path. |

### mpv

Searches a video library, draws random picks from it and plays videos in mpv through its IPC socket.

| Setting | Default | Meaning |
|---|---|---|
| `root` | required | Library directory, scanned recursively. |
| `extensions` | none | File extensions considered, without the dot. |
| `hide_dot_directories` | `true` | Skip directories whose name starts with `.`. |
| `order` | `bytewise` | Search order: `bytewise`, `filesystem` or `collate`. |
| `collation` | first preferred language | BCP 47 tag of the `collate` order, empty for the root collation. |
| `socket` | required | Path of mpv's IPC socket. |
| `player` | `mpv` | Player argv prefix. |
| `random_prefix` | `mpv random` | Leading words that select random picks. |
| `random_count` | 12 | Number of random picks. |
| `status_query` | `mpv` | Words that show the player state, playlist navigation and the playlist. |
| `timeout_ms` | 200 | Deadline for one IPC exchange. |
| `append_keeps_shown` | `true` | Keep the results shown after "Add to playlist". |

### pass

Lists the credentials of one Secret Service collection and copies a username or a secret. Once loaded, it stays loaded until the host restarts.

| Setting | Default | Meaning |
|---|---|---|
| `collection` | required | Collection label, or a D-Bus object path starting with `/`. |
| `username_attributes` | `[UserName, username, user]` | Attribute names tried in order for the username. |
| `username_skip_label_name` | `false` | Skip a username equal to the label's last component. Some basic password managers without username support might supply a bogus username that equals its entry label. |
| `icon` | `password-copy` | Image of every item, an icon theme name or a path. |

### status-codes

Lists the IANA HTTP status codes or the SMTP reply codes by code prefix or by name. One instance serves one protocol.

| Setting | Default | Meaning |
|---|---|---|
| `protocol` | required | `http` or `smtp`. |

### totp

Lists the entries of an encrypted TOTP database and copies the current or the next code. Decimal codes and Steam's format are supported. The first query offers an Unlock item that asks for the passphrase.

| Setting | Default | Meaning |
|---|---|---|
| `database` | `totp.kltotp` | Database path, relative paths resolve against the config directory. |
| `icon` | `dialog-password` | Image of entries without their own, an icon theme name or a path. |
| `lock_after_seconds` | 300 | Lifetime of the key after an unlock, suspended time included. |
| `hide_obsolete` | `false` | Hide entries marked with `kbd-launcher-totp edit LABEL --obsolete`. |

### unicode

Shows a code point from its `U+` notation, searches code points by name, or lists the code points of typed or pasted characters.

| Setting | Default | Meaning |
|---|---|---|
| `mode` | `notation` | `notation` reads hexadecimal digits, `name` searches names, `character` lists every code point of the input. |

### uuid

Generates a UUIDv7 or UUIDv4 by argument. Tab generates a new one. It has no settings.

### virsh

Lists libvirt domains with their state, opens them in virt-viewer, boots and shuts them down.

| Setting | Default | Meaning |
|---|---|---|
| `uri` | `qemu:///system` | libvirt connection URI. |
| `viewer` | `virt-viewer` | Viewer argv prefix. |
| `icon_running` | `media-playback-playing` | Image of running domains. |
| `icon_paused` | `media-playback-paused` | Image of paused domains. |
| `icon_suspended` | `system-suspend` | Image of domains suspended by the guest. |
| `icon_crashed` | `dialog-error` | Image of crashed domains. |
| `icon_stopped` | `media-playback-stopped` | Image of inactive domains. |

## Build options

Each option takes `AUTO`, `ON` or `OFF`, `AUTO` by default. `AUTO` builds the feature if its dependencies are found. `ON` fails the configure step without them. The other plugins are always built.

| Option | Builds | Dependencies |
|---|---|---|
| `KBD_LAUNCHER_PLUGIN_CALC` | `calc` | `gmp`, `mpfr` |
| `KBD_LAUNCHER_PLUGIN_DNS` | `dns` | `libcares` 1.28 or later |
| `KBD_LAUNCHER_PLUGIN_JMDICT` | `jmdict` | `expat` 2.4 or later, and `zlib-ng` or `zlib` |
| `KBD_LAUNCHER_PLUGIN_PASS` | `pass` | `libsecret-1` |
| `KBD_LAUNCHER_PLUGIN_TOTP` | `totp` | `libsodium` |
| `KBD_LAUNCHER_PLUGIN_VIRSH` | `virsh` | `libvirt` |
| `KBD_LAUNCHER_MPV_THUMBNAILS` | `mpv` thumbnails | `libffmpegthumbnailer` |
