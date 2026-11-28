# Progress report

Last updated 2026-11-28.

This report tracks where the implementation stands relative to the plan. It is updated as items land, following these rules.

- The status paragraph is rewritten on every update and stays under 80 words. It names the last landed item, the next item, the plan revision and the test count, plus at most one open caveat. It never recounts plan revisions or landed items, because the changelog and the checked-off items already hold them.
- TODO items are keyword based, never full sentences.
- A finished item is checked off without adding anything. If what landed differs from the item, the item is rewritten at its current length.
- Unchecked items are rewritten as the implementation materializes and upcoming work becomes concrete.
- The changelog keeps only entries with a clear justification, such as deviations from the plan, technology changes or hard problems that got solved. Routine progress stays out of it. An entry stays under 80 words, preferably 30 to 50, and states the decision and its reason rather than the investigation.

## Status

Last landed: the plugin ABI header, `str.h` and `types.h`. Next: paths, log and the env snapshot. Plan 0001 is at spec revision 7 and impl revision 4; 0002 is a rough revision 1. The suite has 3 test cases.

## References

- [`docs/plans/0001-initial.md`](docs/plans/0001-initial.md) is the initial plan's specification, referred to as 0001 below.
- [`docs/plans/0001-initial-impl.md`](docs/plans/0001-initial-impl.md) is its implementation part.
- [`docs/plans/0002-bundled-plugins.md`](docs/plans/0002-bundled-plugins.md) specifies the bundled plugins, referred to as 0002 below; [`0002-bundled-plugins-impl.md`](docs/plans/0002-bundled-plugins-impl.md) is its implementation part.

## TODO

The order is the intended implementation order and may be resorted.

1. [x] Build: Qt 6.9, QML module, PCRE2, rapidyaml
2. [x] Build: `KBD_LAUNCHER_X11`, xcb
3. [x] Plugin ABI header
4. [ ] Paths, log, env snapshot
5. [ ] Config: guarded parse, conversion, validation
6. [ ] Triggers: prefix, regex, captures
7. [ ] Plugin loader, ABI version check
8. [ ] Instance workers, task deque, host services
9. [ ] Results: staging, cap, item validation
10. [ ] Host: routing, generations, wake fd, drain
11. [ ] Selection: modes, navigation
12. [ ] Singleton lock, IPC thread, client
13. [ ] Spawn, open, copy, sensitive copy
14. [ ] Builtin quit, reload, help; reload flow
15. [ ] UI: window, placement, activation, focus loss
16. [ ] UI: theme, result model, QML delegates
17. [ ] UI: key filter, Alt tap, Ctrl+U, action menu
18. [ ] UI: image provider, visibility hints
19. [ ] QML source rules test
20. [ ] Plugins: video files, desktop entries
21. [ ] 0002 plugins: freerdp, video-random, mpv
22. [ ] 0002 plugins: dns, virsh, pass

## Changelog

- 2026-11-28: Qt Quick replaces the Qt Widgets preference. Mixed grid and list sections, the popup shadow and the CSS-like styling would need a fully custom-painted results view in Widgets. QML stays purely declarative.
- 2026-11-28: Children get the host's original environment back instead of a Wayland-only removal of X11 selectors. The host knows which variables it overrode, so no session detection is needed.
- 2026-11-28: Host-to-plugin strings are NUL-terminated, while plugin-to-host strings stay length-only. Plugins pass paths and settings to C interfaces without copying, and slices stay free. Plugin lengths and counts are capped and checked before allocation, which keeps a wrong length from corrupting host memory.
