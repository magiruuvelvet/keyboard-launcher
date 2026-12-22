# keyboard-launcher: bundled plugins implementation

Revision 25, 2026-12-19. [`0002-bundled-plugins.md`](0002-bundled-plugins.md) is the specification.

- Each plugin is a `MODULE` library under `src/plugins/<name>`.
- Each plugin adds an `example.yaml` instance snippet and registers it with `kbd_launcher_example_snippet` at the rank listed in `cmake/example_config.cmake`.
