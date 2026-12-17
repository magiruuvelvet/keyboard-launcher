# keyboard-launcher: resize flash while typing

Revision 2, 2026-12-17. Base specification: [`0001-initial.md`](0001-initial.md). Implementation part: [`0004-resize-flash-impl.md`](0004-resize-flash-impl.md).

> **Draft, low priority.** Which fix applies depends on the investigation in the implementation part.

## 1. Problem

- On X11 and XWayland under a compositor, the whole window, input bar included, briefly turns see-through while typing, but only while items match. Other keyboard launchers built the same way show the same or a similar effect.
- Each keystroke starts a new generation, which clears every section at once (0001 section 7.3). The window shrinks to the input bar, then grows again as the new results arrive: two resizes per keystroke.
- A translucent window that resizes under a compositor shows an empty buffer until the next frame at the new size is drawn.
- Navigation resizes the window too, whenever the selection moves between an item with elided text and one without, since the footer's full-text block grows the window (0001 section 7.4). A height hold per generation doesn't cover this case.

## 2. Height hold

Applies only if the investigation adopts it.

- A new generation keeps the current height until its first result or diagnostic arrives, or until a hold time passes. After that the height follows the content again.
- Growing takes effect at once, also during a hold.
- The hold changes only the height. The cleared sections render nothing, and nothing in them can be selected.

## 3. Rejected alternatives

- Keeping the previous generation's items visible until new results arrive was rejected because stale items would stay selectable and could be activated.
