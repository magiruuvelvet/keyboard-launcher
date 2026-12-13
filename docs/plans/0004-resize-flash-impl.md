# keyboard-launcher: resize flash implementation

Revision 1, 2026-12-09. Specification: [`0004-resize-flash.md`](0004-resize-flash.md).

## Investigation

- Log `App::fit_height` calls and confirm the shrink and regrow on each keystroke.
- Compare native X11 with XWayland, and the compositor on with off.
- Run with `QSG_RENDER_LOOP=basic`. A smaller flash points at render-thread timing after the resize.
- Check whether the window manager supports `_NET_WM_SYNC_REQUEST`, which Qt's xcb backend uses when XSync is available, and whether synced resizes remove the flash.

## Candidate fixes

In order of cost:

- Height hold: `ResultModel` keeps the old viewport height on a generation start until the first update arrives or a hold timer of about 100 to 150 ms fires. Needs a generation-start notification from the host to the model.
- Fixed-size window: while shown, the OS window stays at `window.max_height` plus the shadow margins, and only the frame and shadow follow the content. A `QWindow::setMask` covering the frame and shadow cuts off input and drawing below it. On xcb that sets the X shape. Touches placement, `ResultModel::window_height`, the `anchor.window` frame rect used for menu placement, and the hide and show sizing in `App`.
- Both together, if the hold alone still flashes whenever the result count changes.
