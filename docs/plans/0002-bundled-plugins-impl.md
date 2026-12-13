# keyboard-launcher: bundled plugins implementation

Revision 10, 2026-12-13. Specification: [`0002-bundled-plugins.md`](0002-bundled-plugins.md).

- Each plugin is a `MODULE` library under `src/plugins/<name>`.
- Each plugin adds an `example.yaml` instance snippet and registers it with `kbd_launcher_example_snippet` at the rank listed in `cmake/example_config.cmake`.
- `KBD_LAUNCHER_PLUGIN_VIRSH` takes `AUTO` (default), `ON` or `OFF` through `kbd_launcher_feature_pkg` from `cmake/feature_pkg.cmake`, like `KBD_LAUNCHER_PLUGIN_UNICODE`, with libvirt as the pkg-config module.

## desktop-entries

- The plugin lives in `src/plugins/desktop-entries` and has no third-party dependency.
- `directories`, `Icon` and `Path` go through `str_expand_path` from `core/str.h`. The filter goes through `kbl_host::filter_match`.
- The directory scan uses `opendir`/`readdir` without recursion and checks each `*.desktop` name with `stat`, never `lstat`, keeping the first file per name across directories.
- The entry parser is a single pass over the file into the `[Desktop Entry]` group and the `[Desktop Action <id>]` groups, resolving each localized key to its single selected value while parsing. For `Name`, the unlocalized value is kept next to it for the filter.
- The `Exec` tokenizer and field code expansion are a free function from value, title, icon and file path to argv or failure, testable without files.
- `launcher` is read and validated in `create` into a template argv plus the index of the placeholder slot, or none. "Launch" then substitutes `{desktop}` per item with a plain non-rescanning replace.
- No ABI service delivers the preferred languages yet. Until one exists, localized keys fall back to the unlocalized key, and the filter reads `Name` alone.
- Tests cover the `Exec` rules (quoting escapes, unterminated quotes, a `"` inside an unquoted argument, `%%`, `%i` with and without `Icon`, `%c`, `%k`, dropped `%f`/`%U` arguments, unknown codes, two file codes), the string escapes before unquoting, `Hidden` and `Terminal` skips, `Type` other than `Application`, first-directory precedence, the `Actions` order with a missing group, the localized lookup order, a filter term that matches only the unlocalized `Name`, the selected `Name[...]` or a non-selected `Name[...]` (the last one matching nothing), the icon kinds including `~` and a relative path, a relative `Path` with and without `launcher`, and the launcher argv (path appended, `{desktop}` alone and inside a slot, twice in one slot, and each `create` failure).

## freerdp

- The plugin lives in `src/plugins/freerdp` as `kbd_launcher_plugin_freerdp` with output name `freerdp`, has no third-party dependency and registers its snippet at rank 20.
- `create` reads `file` through `kbl_host::yaml_load` and walks the tree with `yaml_node` into a vector of connections holding name, argv, subtitle, password flag and the shell-quoted command, all computed once. The document is freed before `create` returns.
- `icon` goes through `kbl_host::expand_path` and, when it contains `/`, is resolved against `kbl_host::config_dir` like the other path settings.
- The `argv[0]` basename check, the subtitle builder and the shell quoting are free functions over string views, testable without a host.
- `test_plugin_host` gains `yaml_load`, `yaml_node` and `yaml_free` backed by `core/yaml_doc.h`. The connection files are written to a `test_scratch.h` directory.
- `unicode_test.cpp` and `mpv_test.cpp` each create an instance inline to check a `create` failure. A `test_plugin_create_fails` helper in `test_plugin.h` replaces both and serves freerdp.
- Tests cover each `create` failure (unknown key, duplicate name, empty `argv`, a rejected client name such as `myxfreerdp`, a missing, empty or repeated `/v:`, a repeated `/u:`, an empty `icon`), the accepted client names with and without a directory and `3` suffix, the subtitle with and without `/u:` and with the `(⚿)` hint, the filter over name and subtitle but not the hint, the icon kinds (default, theme name, `~` path, relative path), and the copied command (bare and quoted arguments, an empty argument, an embedded `'`, `sensitive` with and without `/p:`).

## dns

The specification section is still a draft. c-ares is the candidate library until it gets its revision.

- c-ares 1.28 or later, as pkg-config module `libcares`, keeps the plugin a `MODULE` and leaves wire format parsing to the library. `KBD_LAUNCHER_PLUGIN_DNS` goes through `kbd_launcher_feature_pkg`.
- `ares_query_dnsrec` takes every listed type, reads `resolv.conf` and never consults the hosts file. `ares_dns_addr_to_ptr` builds the `PTR` reverse name.
- The parsed response carries the rcode, and each RR its owner, TTL and typed fields. TXT strings come from `ares_dns_rr_get_abin` and are joined unquoted. The plugin formats the presentation text per type.
- A loop over `ares_process_fds` on the instance worker checks for cancellation between waits and calls `ares_cancel` on cancellation or at the `timeout_ms` deadline.
- `QDnsLookup` lacks `SOA` and `CAA`, needs an event loop on the worker and would force a `STATIC` plugin. ldns blocks without cancellation and pulls in OpenSSL. libresolv differs across glibc, musl and the BSDs and has neither a per-call deadline nor cancellation.
