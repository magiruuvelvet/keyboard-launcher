# keyboard-launcher: totp plugin implementation

Revision 5, 2026-12-15. Specification: [`0005-totp.md`](0005-totp.md).

## Command line tool

- `src/tools/totp/main.cpp` and `CMakeLists.txt`: `keyboard-launcher-totp` over `kbd_launcher_totp_core`, termios echo off on `/dev/tty`, `--passphrase-fd`, `fcntl` lock on `<database>.lock`, writes through `totp_db_encrypt` and `totp_file_replace`
- default database: `totp.kltotp` in the config directory from `paths_resolve`, as the plugin's default
- `src/tools/totp/totp_icons.{h,cpp}`: lexical normal form and containment check (no existing path normalizer in `src/`), copy into `icons/` through a temporary file and rename, content comparison for reuse, called before the database write
- top-level `CMakeLists.txt`: `add_subdirectory` for the tool behind `KBD_LAUNCHER_BUILD_PLUGIN_TOTP`
- tests: image inside `icons/` kept with normalized path, image outside copied, identical name and content reused, differing content refused
