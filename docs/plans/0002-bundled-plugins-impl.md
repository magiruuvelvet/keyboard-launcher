# keyboard-launcher: bundled plugins implementation

Revision 1, 2026-11-28. Specification: [`0002-bundled-plugins.md`](0002-bundled-plugins.md).

- Each plugin is a `MODULE` library under `src/plugins/<name>`.
- `KBD_LAUNCHER_PLUGIN_VIRSH` takes `AUTO` (default), `ON` or `OFF`. `AUTO` looks for libvirt through `pkg_check_modules` and prints a configure message saying whether the plugin is built. `ON` fails the configure step when libvirt is missing.
