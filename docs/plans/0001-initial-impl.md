# keyboard-launcher: initial implementation

Revision 41, 2026-12-20. [`0001-initial.md`](0001-initial.md) is the specification. [`0001-initial-mockup.html`](0001-initial-mockup.html) is the UI mockup.

## Translation

- Replace formatted strings in host diagnostics with message templates and named arguments. This includes config conversion and validation, plugin loader reasons, and `instance <name>: <reason>` in `host.cpp`.
- Store the diagnostics unrendered in the host. Render them in the source language for the log and IPC. Render them through `i18n_translate` in `src/ui` for display.
- Translate nested texts, such as the expected-value descriptions in `config_yaml.cpp`, before using them as arguments. Don't change third-party messages (PCRE2, rapidyaml).

## Buffer and SVG images

- Add `typedef struct kbl_image { uint32_t kind; kbl_str data; uint32_t width; uint32_t height; } kbl_image;` to `plugin_abi.h`. It replaces `kbl_item::image` and `kbl_item::image_kind`.
- Change the `set_image` parameters to `(instance, generation, key, const kbl_image *image)`. Discard and log a null `image`.
- Renumber the kinds to `KBL_IMAGE_FILE = 1`, `KBL_IMAGE_BUFFER = 2`, `KBL_IMAGE_SVG = 3`, `KBL_IMAGE_ICON = 4`, `KBL_IMAGE_TEXT = 5`.
- Add the limits `KBL_MAX_BUFFER_IMAGE_SIDE = 1024`, `KBL_MAX_SVG_IMAGE_LEN = 1048576`, `KBL_MAX_IMAGE_PAYLOAD = 67108864`.
- State in the `kbl_str` comment that `kbl_image::data` of `buffer` and `svg` is bytes.
- Add `buffer` and `svg` to `image_kind` in `results.h`. Add `width`, `height` and a 64-bit content digest to `item_image`. Compute the digest once during the copy. `ref` contains the payload. The cache key and the ready list use the digest for both kinds instead of the payload.
- Change the parameter of `results_copy_image` to `const kbl_image &`. Skip the UTF-8 check and the string length limit for `buffer` and `svg`. Check the sides and the exact length of `buffer` before copying. Check the length of `svg`.
- Count accepted payload bytes per generation in `instance_staging` in `instance.cpp`, and reset the count with the generation. Check the quota in `stage_items` and `stage_image` under the staging lock, since copying runs outside it. Drop and log payloads beyond the quota.
- In `image_provider.cpp`, wrap a `buffer` payload as `QImage::Format_RGBA8888`, convert it to premultiplied and scale it down on the decode pool. Don't scale it up. Decode `svg` with `QImageReader` on a `QBuffer` with format `svg` on the decode pool, with the size rules of an `svg` file. Use the thumbnail area for `file`, `buffer` and `svg` in grid cells in `lookup`.
- Extend the ready check in `result_model.cpp` from `file` to the two new kinds.
- Migrate every `item.image`, `item.image_kind` and `set_image` call in bundled plugins, builtins and test fixtures to `kbl_image`. Don't change the signature of `str_setting_image`.
- Test these cases in `test/core/results_test.cpp`: `buffer` sides 0, 1024 and 1025, `buffer` length one byte short and one byte long, `svg` at 1 MiB and one byte above, valid `svg` with non-UTF-8 bytes, ignored width and height on other kinds.
- Test these cases in `test/core/instance_test.cpp`: a payload total equal to the quota, a pushed item and a `set_image` beyond the quota, a smaller later payload within the quota, a new generation with a count of zero.
- Update `test/core/plugin_abi_c.c` and `plugin_abi_test.cpp` for the new struct and kind values.

## Configuration parsing

rapidyaml's error callbacks must not return. Without exceptions, the parse guard uses `longjmp` to exit an arena-backed parser. This skips destructors and restricts the guarded region to trivially destructible locals. It also causes TSan to abort on musl, since TSan misreads the unmangled `jmp_buf` stack pointer. Replace rapidyaml with a C YAML parser with status returns, such as libyaml, or with a softfork of rapidyaml that returns errors as values. Both options remove the guard and the arena.

## Disabled full-text label

- The full-text label (`full_text.qml`, `label_place`, the label timer) is disabled. The build doesn't include its QML file, and the code for its creation and timer connection is commented out. The footer's full-text block replaces it.
