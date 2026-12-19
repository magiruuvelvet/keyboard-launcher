# keyboard-launcher: bundled plugins implementation

Revision 24, 2026-12-18. Specification: [`0002-bundled-plugins.md`](0002-bundled-plugins.md).

- Each plugin is a `MODULE` library under `src/plugins/<name>`.
- Each plugin adds an `example.yaml` instance snippet and registers it with `kbd_launcher_example_snippet` at the rank listed in `cmake/example_config.cmake`.

## mpv highlight

- Status mode sets `KBL_ITEM_HIGHLIGHT` on the current entry's playlist item.
- `src/plugins/mpv/example.yaml`: `show_highlights: true` after `private_dir`.
- `test/plugins/mpv_test.cpp`: only the current entry's item carries the flag, in the existing playlist case.
