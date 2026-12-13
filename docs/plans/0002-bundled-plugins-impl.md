# keyboard-launcher: bundled plugins implementation

Revision 8, 2026-12-13. Specification: [`0002-bundled-plugins.md`](0002-bundled-plugins.md).

- Each plugin is a `MODULE` library under `src/plugins/<name>`.
- Each plugin adds an `example.yaml` instance snippet and registers it with `kbd_launcher_example_snippet` at the rank listed in `cmake/example_config.cmake`.
- `KBD_LAUNCHER_PLUGIN_VIRSH` takes `AUTO` (default), `ON` or `OFF` through `kbd_launcher_feature_pkg` from `cmake/feature_pkg.cmake`, like `KBD_LAUNCHER_PLUGIN_UNICODE`, with libvirt as the pkg-config module.

## mpv

- The plugin lives in `src/plugins/mpv`.
- `KBD_LAUNCHER_MPV_THUMBNAILS` goes through `kbd_launcher_feature_pkg` as well. It looks for `libffmpegthumbnailer`, links it dynamically and sets a compile definition that gates every thumbnail source line with `#if`.
- The library scan walks with `opendir`/`readdir`, skips directory symlinks via `lstat`, resolves file symlinks via `stat` and sorts once by relative path afterwards.
- Search and random filtering go through `kbl_host::filter_match`.
- The random draw is a partial Fisher-Yates over the indices of matching files, seeded once per instance from `std::random_device`.
- The IPC client uses an `AF_UNIX` stream socket, `poll` against the `timeout_ms` deadline and newline-delimited JSON commands. Replies are parsed only for `error` and the `get_property` data of `media-title` and `pause`.
- The status item key starts with `/`, which no relative path can.
- The thumbnail pool has a fixed thread count, a mutex-guarded queue reordered on each `visible` call, and a stop flag with join in `destroy`. Each job calls `video_thumbnailer_generate_thumbnail_to_file` with `thumbnail_size = 512`, `seek_percentage = 10` and PNG output into `<hash>.png.tmp`, then `utimensat` and `rename`.
- Tests cover mode selection, filtering over relative paths (with titles that mix brackets, dashes and non-ASCII text), the trailing-space completion toggle, thumbnail name stability and validity by modification time, and IPC exchanges against a scratch `AF_UNIX` server for the `quit` wait, the `loadfile` fallback and the pause toggle.

## desktop-entries

- The plugin lives in `src/plugins/desktop-entries` and has no third-party dependency.
- `directories`, `Icon` and `Path` go through `kbl_host::expand_path`. The filter goes through `kbl_host::filter_match`.
- The directory scan uses `opendir`/`readdir` without recursion and checks each `*.desktop` name with `stat`, never `lstat`, keeping the first file per name across directories.
- The entry parser is a single pass over the file into the `[Desktop Entry]` group and the `[Desktop Action <id>]` groups, resolving each localized key to its single selected value while parsing. For `Name`, the unlocalized value is kept next to it for the filter.
- The `Exec` tokenizer and field code expansion are a free function from value, title, icon and file path to argv or failure, testable without files.
- `launcher` is read and validated in `create` into a template argv plus the index of the placeholder slot, or none. "Launch" then substitutes `{desktop}` per item with a plain non-rescanning replace.
- No ABI service delivers the preferred languages yet. Until one exists, localized keys fall back to the unlocalized key, and the filter reads `Name` alone.
- Tests cover the `Exec` rules (quoting escapes, unterminated quotes, a `"` inside an unquoted argument, `%%`, `%i` with and without `Icon`, `%c`, `%k`, dropped `%f`/`%U` arguments, unknown codes, two file codes), the string escapes before unquoting, `Hidden` and `Terminal` skips, `Type` other than `Application`, first-directory precedence, the `Actions` order with a missing group, the localized lookup order, a filter term that matches only the unlocalized `Name`, the selected `Name[...]` or a non-selected `Name[...]` (the last one matching nothing), the icon kinds including `~` and a relative path, a relative `Path` with and without `launcher`, and the launcher argv (path appended, `{desktop}` alone and inside a slot, twice in one slot, and each `create` failure).

## dns

The specification section is still a draft. c-ares is the candidate library until it gets its revision.

- c-ares 1.28 or later, as pkg-config module `libcares`, keeps the plugin a `MODULE` and leaves wire format parsing to the library. `KBD_LAUNCHER_PLUGIN_DNS` goes through `kbd_launcher_feature_pkg`.
- `ares_query_dnsrec` takes every listed type, reads `resolv.conf` and never consults the hosts file. `ares_dns_addr_to_ptr` builds the `PTR` reverse name.
- The parsed response carries the rcode, and each RR its owner, TTL and typed fields. TXT strings come from `ares_dns_rr_get_abin` and are joined unquoted. The plugin formats the presentation text per type.
- A loop over `ares_process_fds` on the instance worker checks for cancellation between waits and calls `ares_cancel` on cancellation or at the `timeout_ms` deadline.
- `QDnsLookup` lacks `SOA` and `CAA`, needs an event loop on the worker and would force a `STATIC` plugin. ldns blocks without cancellation and pulls in OpenSSL. libresolv differs across glibc, musl and the BSDs and has neither a per-call deadline nor cancellation.
