# keyboard-launcher: bundled plugins implementation

Revision 6, 2026-12-13. Specification: [`0002-bundled-plugins.md`](0002-bundled-plugins.md).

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

## calc

- The plugin lives in `src/plugins/calc` and registers its snippet at rank 5.
- `KBD_LAUNCHER_PLUGIN_CALC` goes through `kbd_launcher_feature_pkg` from a new `cmake/dep_calc.cmake`, included next to `cmake/dep_icu.cmake`, with the pkg-config modules `gmp` and `mpfr`. Both link dynamically.
- The plugin source holds no `float`, `double` or `long double`, and calls no GMP or MPFR function that converts from or to them (`mpq_set_d`, `mpfr_set_d`, `mpfr_get_d` and the like). `mpf_t` stays unused.
- A value is a tagged struct over `mpq_t` and `mpfr_t` at 256 bits precision with `MPFR_RNDN`. Exact to approximate conversion uses `mpfr_set_q`.
- A recursive descent parser evaluates while parsing and returns a status enum separating incomplete input, which yields nothing, from domain errors and overflow, which become the diagnostic.
- Literals parse into `mpz` digits and a decimal exponent, never through a float. A literal whose digit count would cross the limit goes to `mpfr_set_str` instead.
- GMP aborts on allocation failure. The digit limit is checked before every operation that can grow a value, with `mpz_sizeinbase` estimates for `^` (exponent times base size) and for literal exponents, so no exact allocation exceeds it.
- Exact roots use `mpz_root` on numerator and denominator after the reduced fraction's sign check, falling back to MPFR when either remainder is nonzero.
- Exact `round` adds or subtracts one half before truncating toward zero. MPFR's `mpfr_round` already rounds halves away from zero.
- Termination of an exact decimal expansion is checked by stripping factors 2 and 5 from the reduced denominator. Exact decimals are printed from `mpz` scaled by `10^max(a, b)`.
- Approximations print through `mpfr_get_str` in base 10 with 50 digits, then trailing zeros are stripped and the positional or exponent form chosen from the returned exponent.
- MPFR's thread-local constant caches are released with `mpfr_free_cache2(MPFR_FREE_LOCAL_CACHE)` at the end of each query, since the plugin can't rely on `destroy` running on the query thread.
- The unit set is one `constexpr` table of symbol, kind, translatable name and exact value as numerator and denominator decimal strings, read into `mpq_t` in `create`. Temperatures add an offset field, `rad` a flag for the `pi` factor, and aliases are extra rows pointing at their unit. Fan-out walks the table, skipping alias rows.
- Base literals parse with `mpz_set_str` on the digits after the prefix. Base output uses `mpz_get_str` with bases 16, 8 and 2, which already emits lowercase digits.
- Tests cover `0.1+0.2` giving `0.3`, precedence (`-2^2`, right-associative `^`), incomplete input (`3+`, `sqrt(`) yielding nothing, each diagnostic case, exact roots (`sqrt(9/4)`) against approximate ones (`sqrt(2)`), the three title and subtitle forms, the completion parentheses for a fraction and a negative result, `round` halves, the positional and exponent bounds of approximations, the digit limit falling back to an approximation (`3^1000000`), exponent overflow (`exp(1e100)`), the `5eV` exponent rule, fan-out order without the source unit, a single `to` target, an unknown or partial unit yielding nothing, each unit diagnostic, temperature offsets (`-40 C to F`), an exact conversion completion (`5 km to mi`), the approximate `rad` path, multi-word symbols (`fl oz`, `imp gal`), base literals, and base output for a negative integer and for a non-integer.

## desktop-entries

- The plugin lives in `src/plugins/desktop-entries` and has no third-party dependency.
- `directories`, `Icon` and `Path` go through `kbl_host::expand_path`. The filter goes through `kbl_host::filter_match`.
- The directory scan uses `opendir`/`readdir` without recursion and checks each `*.desktop` name with `stat`, never `lstat`, keeping the first file per name across directories.
- The entry parser is a single pass over the file into the `[Desktop Entry]` group and the `[Desktop Action <id>]` groups, resolving each localized key to its single selected value while parsing. For `Name`, the unlocalized value is kept next to it for the filter.
- The `Exec` tokenizer and field code expansion are a free function from value, title, icon and file path to argv or failure, testable without files.
- `launcher` is read and validated in `create` into a template argv plus the index of the placeholder slot, or none. "Launch" then substitutes `{desktop}` per item with a plain non-rescanning replace.
- No ABI service delivers the preferred languages yet. Until one exists, localized keys fall back to the unlocalized key, and the filter reads `Name` alone.
- Tests cover the `Exec` rules (quoting escapes, unterminated quotes, a `"` inside an unquoted argument, `%%`, `%i` with and without `Icon`, `%c`, `%k`, dropped `%f`/`%U` arguments, unknown codes, two file codes), the string escapes before unquoting, `Hidden` and `Terminal` skips, `Type` other than `Application`, first-directory precedence, the `Actions` order with a missing group, the localized lookup order, a filter term that matches only the unlocalized `Name`, the selected `Name[...]` or a non-selected `Name[...]` (the last one matching nothing), the icon kinds including `~` and a relative path, a relative `Path` with and without `launcher`, and the launcher argv (path appended, `{desktop}` alone and inside a slot, twice in one slot, and each `create` failure).
