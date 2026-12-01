# Progress report

Last updated 2026-12-01.

This report tracks where the implementation stands relative to the plan. It is updated as items land, following these rules.

- The status paragraph is rewritten on every update and stays under 80 words. It names the last landed item, the next item, the plan revision and the test count, plus at most one open caveat. It never recounts plan revisions or landed items, because the changelog and the checked-off items already hold them.
- TODO items are keyword based, never full sentences.
- A finished item is checked off without adding anything. If what landed differs from the item, the item is rewritten at its current length.
- Unchecked items are rewritten as the implementation materializes and upcoming work becomes concrete.
- The changelog keeps only entries with a clear justification, such as deviations from the plan, technology changes or hard problems that got solved. Routine progress stays out of it. An entry stays under 80 words, preferably 30 to 50, and states the decision and its reason rather than the investigation.

## Status

Last landed: the plugin loader with its ABI version and descriptor checks. Next: instance workers, the task deque and host services. Plan 0001 is at spec revision 11 and impl revision 8; 0002 is a rough revision 2. The suite has 43 test cases. The xcb override in `main()` waits for role dispatch.

## References

- [`docs/plans/0001-initial.md`](docs/plans/0001-initial.md) is the initial plan's specification, referred to as 0001 below.
- [`docs/plans/0001-initial-impl.md`](docs/plans/0001-initial-impl.md) is its implementation part.
- [`docs/plans/0002-bundled-plugins.md`](docs/plans/0002-bundled-plugins.md) specifies the bundled plugins, referred to as 0002 below; [`0002-bundled-plugins-impl.md`](docs/plans/0002-bundled-plugins-impl.md) is its implementation part.

## TODO

The order is the intended implementation order and may be resorted.

1. [x] Build: Qt 6.9, QML module, PCRE2, rapidyaml
2. [x] Build: `KBD_LAUNCHER_X11`, xcb
3. [x] Plugin ABI header
4. [x] Paths, log, env snapshot
5. [x] Config: guarded parse, conversion, validation, UTF-8 check
6. [x] Triggers: prefix, regex, captures, regex diagnostics
7. [x] Plugin loader, ABI version check, descriptor check
8. [ ] Instance workers, task deque, host services
9. [ ] Results: staging, cap, item validation, plugin diagnostics
10. [ ] Host: routing, generations, wake fd, drain, host diagnostics
11. [ ] Selection: modes, navigation, diagnostic rows skipped
12. [ ] Singleton lock, IPC thread, multi-line reply, client, role dispatch, xcb override
13. [ ] Spawn, open, copy, sensitive copy
14. [ ] Builtin quit, reload, help; reload flow, degraded start
15. [ ] UI: window, placement, activation, focus loss
16. [ ] UI: theme, result model, diagnostic rows, QML delegates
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
- 2026-11-28: Diagnostics get their own non-selectable, fully wrapped rows: a pinned host section and per-generation plugin rows through a new host service. An invalid startup config no longer exits; the host runs without instances and shows the errors. The ABI version stays 1, since nothing is released.
- 2026-11-28: Config line numbers come from scalar offsets mapped onto the original source, not from rapidyaml locations. `val_location` raises an error for scalars that filtering moved into the arena, which would fire outside the guarded parse.
- 2026-11-28: The runtime directory and the temporary root are also refused when they grant group or other permissions. Both can fall back to the shared `/tmp`, and an existing directory with wider permissions would leak the socket and instance files.
- 2026-11-29: Regex triggers also compile with `PCRE2_NEVER_BACKSLASH_C`. `\C` matches a single byte even in UTF mode, which could hand plugins a capture that is not valid UTF-8.
