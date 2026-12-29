# Progress report

Last updated 2026-12-29.

This report tracks the implementation progress of the plans. Update it after each completed TODO item. Follow these rules:
- Rewrite the status paragraph on every update. Write fewer than 80 words. State the last completed item and a maximum of one open caveat. Do not include the history of plan revisions or completed items.
- Write TODO items as keyword phrases. Do not write full sentences.
- Check off a completed item without additional text. If the completed work differs from the item, rewrite the item at its current length.
- Rewrite unchecked items when the implementation provides more concrete details about the remaining work.

## Status

The filter services match each word at its own, non-overlapping position. `filter_rank` counts the best placement. For filters with many overlapping words, the search can reach its limit and miss a match.

## References

- [`docs/plans/0001-initial.md`](docs/plans/0001-initial.md) is the initial plan's specification, referred to as 0001 below.
- [`docs/plans/0001-initial-impl.md`](docs/plans/0001-initial-impl.md) is its implementation part.
- [`docs/plans/0002-bundled-plugins.md`](docs/plans/0002-bundled-plugins.md) specifies the bundled plugins, referred to as 0002 below; [`0002-bundled-plugins-impl.md`](docs/plans/0002-bundled-plugins-impl.md) is its implementation part.
- [`docs/plans/0003-i18n.md`](docs/plans/0003-i18n.md) specifies internationalization, referred to as 0003 below. Its catalogs are a draft until the catalog format is chosen.
- [`docs/plans/0004-resize-flash.md`](docs/plans/0004-resize-flash.md) covers the window flashing while typing, referred to as 0004 below; [`0004-resize-flash-impl.md`](docs/plans/0004-resize-flash-impl.md) is its implementation part. It is a low-priority draft until investigated.
- [`docs/plans/0005-totp.md`](docs/plans/0005-totp.md) specifies the `totp` plugin and its command line tool, referred to as 0005 below.
- [`docs/plans/0006-privileged-plugins.md`](docs/plans/0006-privileged-plugins.md) specifies privileged plugins, compiled-in sources outside the plugin ABI, referred to as 0006 below.
- [`docs/plans/0007-builtin.md`](docs/plans/0007-builtin.md) specifies the single `builtin` source, replacing 0001 section 9, referred to as 0007 below.
- [`docs/plans/jmdict-plugin.md`](docs/plans/jmdict-plugin.md) specifies the `jmdict` plugin, referred to as jmdict below.
- [`docs/plans/cedict-plugin.md`](docs/plans/cedict-plugin.md) specifies the `cedict` plugin, referred to as cedict below.

## TODO

The order is the intended implementation order and may be resorted.

- [ ] i18n: host diagnostics as message templates, rendered when shown
- [ ] ABI: `kbl_image`, `buffer` and `svg` image kinds, image payload quota
- [ ] 0004: resize flash while typing (low priority)
- [x] filter service: match each word only once
- [ ] cedict: plugin entry point, settings, `example.yaml` registration in CMake
- [ ] cedict: CC-CEDICT and Unihan parsers, index build, cache
- [ ] cedict: query, ranking, label filters
- [ ] cedict: word, character and help items, README section
