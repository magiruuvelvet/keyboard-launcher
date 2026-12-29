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

- single host process with IPC interface on the command line
- window toggle through an IPC command, for a global key binding in the window manager or compositor
- YAML configuration with reload at runtime
- configuration errors and plugin diagnostics shown in the UI
- user-controlled `prefix`, `regex` (PCRE2) and `any` triggers per plugin instance
- one result section per instance, with list or grid layout
- Tab completion
- action menu per item
- optional mouse support and middle-click paste
- images from the icon theme, image files or text characters
- plugins as shared libraries with a C ABI
- programs launch as detached processes

## Requirements

- C++20 compiler
- CMake 3.31+ (compatible with CMake 4.1)
- Qt 6.9+ for the UI
- ICU (`icu-uc`, `icu-i18n`) for Unicode support
- for optional bundled plugin dependencies see "Build options" below

**Note:** there is currently no CMake install target.

## Configuration

The configuration file is `$XDG_CONFIG_HOME/keyboard-launcher/config.yaml` (falls back to `~/.config/keyboard-launcher/config.yaml`).

`keyboard-launcher --print-example-config` prints an example configuration. It describes all settings and contains an example instance for every plugin in the current build.

`keyboard-launcher reload` or the built-in `reload` command applies configuration changes to the running process.

## X11 mode under Wayland

The `interface.backend` setting selects the display platform. A change requires a restart of keyboard-launcher.

| Value | Meaning |
|---|---|
| `xcb` | X11, through XWayland in a Wayland session. Default on Linux and the BSDs. |
| `auto` | Value of the `QT_QPA_PLATFORM` environment variable, or the Qt default. Default on other platforms. |

On native Wayland, keyboard-launcher can't set its window position or activate its window. Depending on the compositor, the window opens at an unsuitable position or without keyboard focus. The `xcb` value avoids both problems.

The setting applies only to keyboard-launcher. Programs that it starts receive the original value of `QT_QPA_PLATFORM`, including an unset variable.

## Bundled plugins

The tables list the keys of the `settings` mapping of an instance.

- Relative paths start at the directory of the configuration file. A leading `~` is the home directory.
- The value of an `icon` or `icon_*` setting is an icon theme name. A value that contains `/` is the path to an image file.

### built-in

Provides the commands `help`, `quit` and `reload`. This plugin is part of the executable and accepts only `any` triggers.

- `help` lists all instances. Text after its alias filters the list.
- `quit` stops keyboard-launcher.
- `reload` reloads the configuration and all plugins.

| Setting | Default | Meaning |
|---|---|---|
| `commands` | empty | List of active commands. Each entry has a `command` key and an optional `alias` key. The alias is the query for the command. The default alias is the command name. |

### calc

Evaluates arithmetic expressions and converts units and integer bases. Example queries are `2^10`, `5 mi to km` and `255 to hex`. Results are exact unless the calculation requires an approximation.

| Setting | Default | Meaning |
|---|---|---|
| `help_prefix` | none | Query prefix that lists all functions and constants. Text after the prefix filters the list. The instance requires a trigger that matches the prefix. |

### desktop-entries

Lists and starts applications from desktop entry files (`*.desktop`).

| Setting | Default | Meaning |
|---|---|---|
| `directories` | required | Directories with desktop entry files, without subdirectories. If several directories contain the same file name, the first directory has priority. |
| `launcher` | none | Command that starts an application from its desktop entry file, as a list of arguments. The file path replaces `{desktop}`. Without this placeholder, the path is the last argument. If the setting is absent, the plugin runs the `Exec` command from the file. |
| `terminal` | none | Terminal command for entries with `Terminal=true`, as a list of arguments. The application command replaces `{argv}`. Without this placeholder, the application command is at the end. If the setting is absent, the plugin doesn't list these entries. |

### dns

Looks up DNS records with queries such as `dns mx example.com`. An incomplete query lists the record types. The additional type `IDN` converts a domain name between Unicode and punycode without a DNS request.

| Setting | Default | Meaning |
|---|---|---|
| `debounce_ms` | 300 | Delay in milliseconds between the last query change and the lookup. |
| `timeout_ms` | 2000 | Maximum duration of a lookup in milliseconds, including retries. |
| `icon` | `internet-services` | Icon of all results. |

### freerdp

Starts FreeRDP connections from a YAML file and copies their command lines.

| Setting | Default | Meaning |
|---|---|---|
| `file` | required | YAML file with a `connections` list. Each entry has a `name` and an `argv` list. `argv` is the full FreeRDP command, including the program and a `/v:` argument. |
| `icon` | `preferences-desktop-remote-desktop` | Icon of all connections. |

### icon-lookup

Shows the icon with the exact name from the query. This plugin doesn't have settings.

### jmdict

Looks up Japanese words in [JMdict](https://www.edrdg.org/dokuwiki/doku.php?id=wiki_index.php_jmdict-edict_dictionary_project), names in JMnedict and Kanji in [KANJIDIC2](https://www.edrdg.org/dokuwiki/doku.php?id=wiki_index.php_kanjidic_project).

- The search text is a spelling, a reading or a meaning.
- Inflected verbs and adjectives also match their dictionary form.
- A group of JMdict codes such as `(v1,P)` filters the words. An empty search text lists all available codes. The JMdict and JMnedict XML files provide these codes.
- JMnedict contains places, surnames, given names, people and organizations. Its entries match only with a name code, for example `(surname) 田中` or `(place) 銚子`.

The dictionary files aren't distributed with the application. Download them from:
- <https://www.edrdg.org/pub/Nihongo/JMdict.gz>
- <https://www.edrdg.org/pub/Nihongo/JMnedict.xml.gz>
- <https://www.edrdg.org/kanjidic/kanjidic2.xml.gz>

This plugin requires at least 1 of these files. JMdict and KANJIDIC2 are recommended.

The [Electronic Dictionary Research and Development Group](https://www.edrdg.org/) publishes these files under the [CC BY-SA 4.0 license](https://www.edrdg.org/edrdg/licence.html).

| Setting | Default | Meaning |
|---|---|---|
| `jmdict` | none | Path to the JMdict file, as gzip or uncompressed XML. |
| `jmnedict` | none | Path to the JMnedict file, as gzip or uncompressed XML. |
| `kanjidic` | none | Path to the KANJIDIC2 file, as gzip or uncompressed XML. |
| `languages` | top-level `language` setting | Languages of the meanings in order of preference, as BCP 47 tags. English is always the last fallback. |
| `icon` | `accessories-dictionary` | Icon of word results. JMnedict results show `名`. Kanji results show the Kanji. |

### mpv

Searches a video library, selects random videos and plays videos in mpv. It also shows the player status and the playlist.

| Setting | Default | Meaning |
|---|---|---|
| `root` | required | Directory of the video library, including subdirectories. |
| `extensions` | none | File extensions of videos, without the dot. The library is empty without this setting. |
| `hide_dot_directories` | `true` | Skip subdirectories with a name that starts with `.`. |
| `order` | `bytewise` | Order of search results. `bytewise` compares the bytes of the path. `filesystem` uses the order of the directory listing. `collate` uses the sorting rules of a language. |
| `collation` | top-level `language` setting | BCP 47 language tag for the `collate` order. An empty value selects the language-independent rules. |
| `socket` | required | Path to the mpv IPC socket. |
| `player` | `[mpv]` | Player command as a list of arguments. The plugin appends the mpv options and the file path. |
| `random_prefix` | `mpv random` | Start of the query for random videos. Additional words filter the videos. |
| `random_count` | 12 | Maximum number of random videos per query. Videos with the same filename in different directories appear only once. |
| `random_repeat_delay` | 0 | Number of random queries before a video can appear again. Videos repeat earlier if too few others match. |
| `status_query` | `mpv` | Query for the player status and the playlist. |
| `timeout_ms` | 200 | Maximum duration of an IPC request in milliseconds. |
| `append_keeps_shown` | `true` | Don't hide the window after the "Add to playlist" action. |

### pass

Lists the entries of one Secret Service collection and copies usernames and secrets.

| Setting | Default | Meaning |
|---|---|---|
| `collection` | required | Label of the collection. A value that starts with `/` is a D-Bus object path. |
| `username_attributes` | `[UserName, username, user]` | Attributes that can contain the username. The first non-empty attribute applies. |
| `username_skip_label_name` | `false` | Ignore a username that is equal to the last component of the entry label. |
| `icon` | `password-copy` | Icon of all entries. |

### status-codes

Lists HTTP status codes or SMTP reply codes. The start of a code or words from its description filter the list. Each protocol requires a separate instance.

| Setting | Default | Meaning |
|---|---|---|
| `protocol` | required | `http` or `smtp`. |

### totp

Lists the entries of an encrypted TOTP database and copies the current or next code. The plugin supports decimal codes and Steam codes. The "Unlock" action opens a passphrase prompt.

`kbd-launcher-totp init` creates the database. `kbd-launcher-totp add LABEL` adds an entry.

| Setting | Default | Meaning |
|---|---|---|
| `database` | `totp.kltotp` | Path to the database. |
| `icon` | `dialog-password` | Icon of entries without a custom image. |
| `lock_after_seconds` | 300 | Seconds between an unlock and the automatic lock, including time in system suspend. Use of the plugin doesn't extend this time. |
| `hide_obsolete` | `false` | Hide entries with the obsolete flag. `kbd-launcher-totp edit --obsolete LABEL` sets the flag. |

### unicode

Shows the name and notation of Unicode code points. Each mode requires a separate instance.

| Setting | Default | Meaning |
|---|---|---|
| `mode` | `notation` | Type of the search text. `notation` is the hexadecimal digits of a code point, such as `20AC`. `name` is a list of words from the character name. `character` is a list of characters to identify. |

### uuid

Generates a UUIDv7 or UUIDv4. Tab generates a new UUID. This plugin doesn't have settings.

### virsh

Lists libvirt domains and their state. The plugin boots, reboots and shuts down domains and opens them in virt-viewer.

| Setting | Default | Meaning |
|---|---|---|
| `uri` | `qemu:///system` | libvirt connection URI. The plugin doesn't support connections that require a password. |
| `viewer` | `[virt-viewer]` | Viewer command as a list of arguments. The plugin appends `--connect <uri> --attach <name>`. |
| `icon_running` | `media-playback-playing` | Icon of running domains. |
| `icon_paused` | `media-playback-paused` | Icon of paused domains. |
| `icon_suspended` | `system-suspend` | Icon of domains in guest standby. |
| `icon_crashed` | `dialog-error` | Icon of crashed domains. |
| `icon_stopped` | `media-playback-stopped` | Icon of inactive domains. |

## Build options

Each option accepts `AUTO`, `ON` or `OFF`. The default is `AUTO`.

- `AUTO` enables the feature if CMake finds its dependencies.
- `ON` enables the feature. The configure step fails if a dependency is missing.
- `OFF` disables the feature.

The build always includes all plugins that are not in the table.

| Option | Builds | Dependencies |
|---|---|---|
| `KBD_LAUNCHER_PLUGIN_CALC` | `calc` | `gmp`, `mpfr` |
| `KBD_LAUNCHER_PLUGIN_DNS` | `dns` | `libcares` 1.28 or later |
| `KBD_LAUNCHER_PLUGIN_JMDICT` | `jmdict` | `expat` 2.4 or later, and `zlib-ng` or `zlib` |
| `KBD_LAUNCHER_PLUGIN_CEDICT` | `cedict` | `zlib-ng` or `zlib` |
| `KBD_LAUNCHER_PLUGIN_PASS` | `pass` | `libsecret-1` |
| `KBD_LAUNCHER_PLUGIN_TOTP` | `totp` | `libsodium` |
| `KBD_LAUNCHER_PLUGIN_VIRSH` | `virsh` | `libvirt` |
| `KBD_LAUNCHER_MPV_THUMBNAILS` | `mpv` thumbnails | `libffmpegthumbnailer` |
