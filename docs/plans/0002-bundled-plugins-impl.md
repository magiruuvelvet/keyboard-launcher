# keyboard-launcher: bundled plugins implementation

Revision 2, 2026-12-10. Specification: [`0002-bundled-plugins.md`](0002-bundled-plugins.md).

- Each plugin is a `MODULE` library under `src/plugins/<name>`.
- `KBD_LAUNCHER_PLUGIN_VIRSH` takes `AUTO` (default), `ON` or `OFF`. `AUTO` looks for libvirt through `pkg_check_modules` and prints a configure message saying whether the plugin is built. `ON` fails the configure step when libvirt is missing.

## mpv

- The plugin lives in `src/plugins/mpv`.
- `KBD_LAUNCHER_MPV_THUMBNAILS` has the same `AUTO`/`ON`/`OFF` semantics as `KBD_LAUNCHER_PLUGIN_VIRSH`. It looks for `libffmpegthumbnailer` through `pkg_check_modules`, links it dynamically and sets a compile definition that gates every thumbnail source line with `#if`.
- The library scan walks with `opendir`/`readdir`, skips directory symlinks via `lstat`, resolves file symlinks via `stat` and sorts once by relative path afterwards.
- The word split and ASCII case-insensitive term match are shared with `builtin.help`'s filter. If that filter sits in an anonymous namespace, it moves to the lowest shared header.
- The random draw is a partial Fisher-Yates over the indices of matching files, seeded once per instance from `std::random_device`.
- The IPC client uses an `AF_UNIX` stream socket, `poll` against the `timeout_ms` deadline and newline-delimited JSON commands. Replies are parsed only for `error` and the `get_property` data of `media-title` and `pause`.
- The status item key starts with `/`, which no relative path can.
- The thumbnail pool has a fixed thread count, a mutex-guarded queue reordered on each `visible` call, and a stop flag with join in `destroy`. Each job calls `video_thumbnailer_generate_thumbnail_to_file` with `thumbnail_size = 512`, `seek_percentage = 10` and PNG output into `<hash>.png.tmp`, then `utimensat` and `rename`.
- Tests cover mode selection, filtering over relative paths (with titles that mix brackets, dashes and non-ASCII text), the trailing-space completion toggle, thumbnail name stability and validity by modification time, and IPC exchanges against a scratch `AF_UNIX` server for the `quit` wait, the `loadfile` fallback and the pause toggle.
