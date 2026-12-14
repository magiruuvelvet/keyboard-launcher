# keyboard-launcher: bundled plugins implementation

Revision 14, 2026-12-14. Specification: [`0002-bundled-plugins.md`](0002-bundled-plugins.md).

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
- `terminal` goes through the same template reader as `launcher`, parameterized by placeholder and by whether the placeholder may sit inside other text, instead of a second copy of the validation. Wrapping is a free function from template and command argv to the final argv, applied wherever an `Exec` argv becomes a `spawn` for a `Terminal=true` entry.
- `create` reads the preferred languages once through the `language` host service and turns them into the ordered list of locale suffixes to try (`ll_CC`, `ll`, duplicates removed), which the entry parser matches against.
- The `Exec` tokenizer gets a comprehensive table-driven test from value to argv or failure, covering simple, complex and every edge case of section 10.6:
  - simple lines: a bare program, plain arguments, runs of spaces, tabs and newlines, leading and trailing separators
  - each quoting form alone and joined within one word: double quotes, single quotes, backslash outside quotes, empty `""` and `''`, a quoted program
  - each double-quote escape, a backslash before any other character inside double quotes, `"` and `\` inside single quotes, `'` inside double quotes, an escaped space, quote and backslash outside quotes
  - reserved characters staying literal, quoted and unquoted
  - real-world lines: Wine `env WINEPREFIX="..." wine C:\\\\...`, `sh -c '...'`, `sh -c "..."` with escapes, Flatpak `@@u %U @@`, Snap `env NAME=value prog %U`
  - string escapes before unquoting: `\\\\` in and outside quotes, `\s` as a quoted and as a separating space
  - every field code alone, inside a word and inside quotes, `%%` next to other codes, replacements with spaces, quotes, backslashes or `%` staying one argument without rescanning, `%i` with and without `Icon`, arguments of only removed codes dropped while `""` stays
  - every failure: unterminated double and single quote, trailing backslash, trailing `%`, an unknown code, two file codes, `%i` inside a word, an empty program after expansion
- Tests cover the `Hidden` skip, `Terminal=true` skipped without `terminal` (with and without `launcher`) and listed with it, `Type` other than `Application`, first-directory precedence, the `Actions` order with a missing group, the localized lookup order for `Name` and `GenericName` (a region tag, a tag without region, a script tag, two languages sharing a base, no language at all), a filter term that matches only the unlocalized `Name`, the selected `Name[...]` or a non-selected `Name[...]` (the last one matching nothing), the icon kinds including `~` and a relative path, a relative `Path` with and without `launcher`, and the launcher argv (path appended, `{desktop}` alone and inside a slot, twice in one slot, and each `create` failure), and the terminal argv (command appended, `{argv}` as a middle and as the last slot, a multi-argument command and one with an empty argument, desktop actions wrapped too, "Launch" left to `launcher` while actions are wrapped, `cwd` kept, and each `create` failure including `{argv}` inside other text).

## dns

The specification section is still a draft. c-ares is the candidate library until it gets its revision.

- c-ares 1.28 or later, as pkg-config module `libcares`, keeps the plugin a `MODULE` and leaves wire format parsing to the library. `KBD_LAUNCHER_PLUGIN_DNS` goes through `kbd_launcher_feature_pkg`.
- `ares_query_dnsrec` takes every listed type, reads `resolv.conf` and never consults the hosts file. `ares_dns_addr_to_ptr` builds the `PTR` reverse name.
- The parsed response carries the rcode, and each RR its owner, TTL and typed fields. TXT strings come from `ares_dns_rr_get_abin` and are joined unquoted. The plugin formats the presentation text per type.
- A loop over `ares_process_fds` on the instance worker checks for cancellation between waits and calls `ares_cancel` on cancellation or at the `timeout_ms` deadline.
- `QDnsLookup` lacks `SOA` and `CAA`, needs an event loop on the worker and would force a `STATIC` plugin. ldns blocks without cancellation and pulls in OpenSSL. libresolv differs across glibc, musl and the BSDs and has neither a per-call deadline nor cancellation.
