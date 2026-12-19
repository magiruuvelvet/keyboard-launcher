# keyboard-launcher: initial implementation

Revision 40, 2026-12-19. Specification: [`0001-initial.md`](0001-initial.md). UI mockup: [`0001-initial-mockup.html`](0001-initial-mockup.html).

## ICU in core

- `cmake/dep_icu.cmake`: a required `pkg_check_modules(ICU REQUIRED IMPORTED_TARGET icu-uc)` like `dep_pcre2.cmake`, included unconditionally. `kbd_launcher_core` links `PkgConfig::ICU` privately with `U_SHOW_CPLUSPLUS_API=0`.
- Drop `KBD_LAUNCHER_PLUGIN_UNICODE`: `unicode` is always built and links `PkgConfig::ICU`.
- Drop `KBD_LAUNCHER_DNS_ICU` and `cmake/dep_dns.cmake`'s second lookup: `dns` always links `PkgConfig::ICU` and loses its `#if KBD_LAUNCHER_DNS_ICU` paths, in the plugin and in `test/CMakeLists.txt`.
- `KBD_LAUNCHER_MPV_ICU` stays, since it also needs `icu-i18n`.
- `src/core/filter.cpp`: fold terms and fields with `u_strFoldCase(..., U_FOLD_CASE_DEFAULT, ...)` over UTF-16, or per code point with `u_foldCase` while decoding UTF-8, and match on the folded UTF-8. Bytes outside valid UTF-8 pass through unfolded. Keep the `memchr` path for terms and fields that are pure ASCII, which `unicode`'s full name scan relies on for its ~3 ms.
- `src/core/filter.cpp`: split the filter on `u_isUWhiteSpace`. Word boundaries add `u_isUWhiteSpace` and `U_GET_GC_MASK(c) & U_GC_P_MASK` to the existing ASCII whitespace and punctuation checks, decoding the code point before and after an occurrence on the folded text.
- `plugin_abi.h`: the `filter_match` and `filter_rank` comments state Unicode simple case folding, `White_Space` term splitting and the Unicode word boundaries instead of the ASCII-only rules.
- `test/core/filter_test.cpp`: `цвет` matches `Цвет`, `äpfel` matches `Äpfel`, U+212A KELVIN SIGN matches `k`, `straße` doesn't match `STRASSE` (simple folding only), invalid UTF-8 compares bytewise, U+3000 and U+00A0 separate filter terms, `«Цвет»` and `色、形` give whole words, a letter after `é` is no word start, and `$`/`|` stay boundaries.
- README: `icu-uc` under Requirements; remove the `KBD_LAUNCHER_PLUGIN_UNICODE` and `KBD_LAUNCHER_DNS_ICU` rows from the build options table.

## Translation

- Host diagnostics become message templates with named arguments instead of formatted strings: config conversion and validation, plugin loader reasons, and `instance <name>: <reason>` in `host.cpp`. The host stores them unrendered, logs them and sends them over IPC rendered in the source language, and `src/ui` renders them through `i18n_translate` when shown. Nested texts such as the expected-value descriptions in `config_yaml.cpp` are translated before they become arguments, while third-party messages (PCRE2, rapidyaml) stay as delivered.

## Buffer and SVG images

- `plugin_abi.h`: `typedef struct kbl_image { uint32_t kind; kbl_str data; uint32_t width; uint32_t height; } kbl_image;` replaces `kbl_item::image` and `kbl_item::image_kind`. `set_image` becomes `(instance, generation, key, const kbl_image *image)`, a null `image` discarded and logged. Kinds renumber to `KBL_IMAGE_FILE = 1`, `KBL_IMAGE_BUFFER = 2`, `KBL_IMAGE_SVG = 3`, `KBL_IMAGE_ICON = 4`, `KBL_IMAGE_TEXT = 5`. New limits `KBL_MAX_BUFFER_IMAGE_SIDE = 1024`, `KBL_MAX_SVG_IMAGE_LEN = 1048576`, `KBL_MAX_IMAGE_PAYLOAD = 67108864`. The `kbl_str` comment notes that `kbl_image::data` of `buffer` and `svg` is bytes.
- `results.h`: `image_kind` gains `buffer` and `svg`. `item_image` gains `width`, `height` and a 64-bit content digest computed once at copy time. `ref` holds the payload. The cache key and the ready list use the digest for both kinds instead of the payload.
- `results_copy_image` takes `const kbl_image &`: no UTF-8 check and no string length limit for `buffer` and `svg`, side and exact length check for `buffer` before copying, length check for `svg`.
- `instance.cpp`: `instance_staging` counts accepted payload bytes per generation and resets with it. `stage_items` and `stage_image` check under the staging lock, since copying runs outside it, and drop and log what exceeds the quota.
- `image_provider.cpp`: `buffer` wraps the payload as `QImage::Format_RGBA8888`, converts to premultiplied and scales down on the decode pool, never up. `svg` goes through `QImageReader` on a `QBuffer` with format `svg` on the decode pool, sized like an `svg` file. `lookup` gives the thumbnail area to `file`, `buffer` and `svg` in grid cells. `result_model.cpp` extends its ready check from `file` to the two new kinds.
- Bundled plugins, builtins and test fixtures: migrate every `item.image`, `item.image_kind` and `set_image` call to `kbl_image`. `str_setting_image` keeps its signature.
- `test/core/results_test.cpp`: `buffer` sides 0, 1024 and 1025, length one byte short and one long, `svg` at 1 MiB and one byte above, non-UTF-8 `svg` accepted, width and height ignored on other kinds.
- `test/core/instance_test.cpp`: quota reached exactly, then exceeded by a pushed item and by a `set_image`, with a smaller later payload still accepted, and a new generation starting from zero.
- `test/core/plugin_abi_c.c` and `plugin_abi_test.cpp`: follow the new struct and kind values.

## Configuration parsing

rapidyaml's error callbacks must not return, so with exceptions off the parse guard `longjmp`s out of an arena-backed parser. That skips destructors, restricts the guarded region to trivially destructible locals, and makes TSan abort on musl, whose unmangled `jmp_buf` stack pointer TSan misreads. A later replacement is either a C YAML parser with status returns, such as libyaml, or a softfork of rapidyaml whose parser propagates errors as return values. Either one removes the guard and the arena.

## Disabled full-text label

- The full-text label (`full_text.qml`, `label_place`, the label timer) is disabled: its QML file is out of the build, and its creation and timer connection are commented out. The footer's full-text block replaces it.
