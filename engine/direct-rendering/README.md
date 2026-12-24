# Direct quad presentation (criterion 3: PASS, 2026-12-24)

Current BB10 direct-rendering source snapshot for WPE WebKit 2.54.4.
These files are the exact sources of the verified `libWPEWebKit` build
(md5 `495b7096db5e6b8d7caed563c5241ed2`, 103,813,964 bytes) and are tracked here because the
build tree under `engine/.cache/` is gitignored.

## What it does

- WebProcess renders the page with Skia into an FBO-backed texture.
- Each `AcceleratedSurface` owns one `QuadPresenter`: a Screen child window in
  the app window group and an EGL window surface on the Skia context's EGL
  config/context. `presentQuad()` blits the FBO texture with a client-side
  vertex array (no VBO), calls `eglSwapBuffers` + `screen_post_window`, and
  restores the previous surfaces/context.
- **Per-view geometry/state:** the UI process (`AcceleratedBackingStore`)
  reads position, size, z-order, visibility and group from the active
  `WPEToplevelBB10` and sends `AcceleratedSurface::SetQuadState` IPC. The
  `WPEToplevelBB10` `quad-state-changed` signal pushes updates immediately on
  geometry/visibility/z-order/group changes. The presenter resizes/recreates
  its EGL surface when geometry changes and destroys its Screen context/window
  and EGL surface when the page/compositor goes away.
- **No readback / no CPU copy on the frame path:** in quad mode
  `didRenderFrame()`/`sendFrame()` skip `glReadPixels`;
  `WPEToplevelBB10::render_buffer()` returns early without copying to UI Screen
  buffers or posting a UI window. The existing IPC frame-done / buffer-release
  loop still drives the compositor.
- **On-demand GL snapshot:** `AcceleratedBackingStore::takeSnapshot()` (used by
  `ViewSnapshot`/navigation/automation paths) sends the synchronous
  `AcceleratedSurface::TakeSnapshot` IPC when quad presentation is active. The
  message is handled on the compositing run loop, finds the target by buffer
  id, and reads the current FBO back into the SHM bitmap (RGBA -> BGRA swizzle)
  before `saveBufferSnapshot()` creates the `ViewSnapshot`. Without this the
  SHM buffer is stale in quad mode because the frame path performs no readback.
  The GLib `webkit_web_view_get_snapshot()` API still uses the DOM
  `WebPage::takeSnapshot` path and was already fresh.
- **Foreground requirement:** `screen_post_window` succeeds (`rc=0`) only
  while the app is the foreground window group. In background/locked state it
  returns `-1` with `errno=16` (`EBUSY`), which is benign; frames resume on
  foreground.
- **Fallback:** disabling with `BB10_PRESENT_QUAD=0`, or a view with no window
  group, uses the shared-memory `glReadPixels` + UI copy path unchanged.
- `BB10_PRESENT_QUAD` defaults **on**; there are no stage/part/solid test
  switches or per-frame debug logs in this build.

## Files (copy into `.cache/src/wpewebkit-dfg/` for rebuild)

| File | Destination under `Source/` |
|---|---|
| `AcceleratedSurface.h/.cpp`, `AcceleratedSurface.messages.in` | `WebKit/WebProcess/WebPage/CoordinatedGraphics/` |
| `ThreadedCompositor.cpp`, `LayerTreeHost.cpp` | `WebKit/WebProcess/WebPage/CoordinatedGraphics/` |
| `AuxiliaryProcessMain.h` | `WebKit/Shared/` |
| `ProcessLauncherGLib.cpp` | `WebKit/UIProcess/Launcher/glib/` |
| `AcceleratedBackingStore.h/.cpp` | `WebKit/UIProcess/wpe/` |
| `WPEToplevelBB10.h/.cpp` | `WebKit/WPEPlatform/wpe/bb10/` (also mirrored in `engine/platform/bb10/`) |
| `PlatformDisplaySkia.cpp` | `WebCore/platform/graphics/skia/` |
| `GLDisplay.cpp` | `WebCore/platform/graphics/egl/` |

Build (inside `bb10-wpe-build`):

```sh
cd /cache/build/wpe-dfg && ninja -j4 WebKit WebProcess
```

## Verified evidence (blackberry-9395, lib c405bb7b)

- Single view: `BB10 quad: presenter ready group=bbdebugapp geometry=0,0
  720x720 z=1 visible=1`; WebProcess/app alive.
- Multi-view live API test on the same shared WebProcess:
  - second view created with `setGeometry 0,240 720x480` + `setZOrder 5`:
    `presenter ready group=bbdebugapp geometry=0,240 720x480 z=5 visible=1`
  - hidden/shown via `setVisible`, resized to `0,300 400x300`:
    `resized geometry=0,300 400x300 z=5 visible=1`
  - destroyed: no crash; WebProcess and first view stayed alive (`views=1`).
- Earlier criterion-3 evidence: user visually confirmed foreground flashing
  alternating colors; 5-minute animation soak (+444 `post rc=0` frames, 0
  fatal, 0 bitmap dumps, 0 UI copy/post).

## Quad-mode snapshot verification (lib 495b7096)

- Engine `snapshot` API on `round.html` (local alternating-color page) returns
  fresh 720x720 PNGs across calls: center pixels changed red `238,0,0` ->
  blue `0,0,204` -> green `0,170,0`.
- Direct `AcceleratedBackingStore::takeSnapshot` self-test (temporary hook,
  removed from the final lib) drove `TakeSnapshot` over IPC on live frames:
  frame 1 (pre-paint) `0,0,0,0`, then frames 2-5 returned the live FBO center
  colors `238,0,0,255` (red), `0,170,0,255` (green), `0,0,204,255` (blue),
  `238,0,0,255` (red); size 720x720. 0 fatal lines, WebProcess/NetworkProcess
  alive.
- Deployment trap: the installed app package stores `libWPEWebKit-2.0.so` and
  `libWPEWebKit-2.0.so.1` as regular files (not symlinks) in addition to
  `.so.1.11.7`; all three must be updated (and pathtrusted) or the app/loader
  keeps the old library. The shell runtime `$D/lib` keeps symlinks, so only
  `.so.1.11.7` is replaced there.

## Known remaining engine work

- Add scroll/high-FPS/video soak and tests on other resolutions/devices
  (Classic 720x720 only so far).
- Root `screen_read_display` captures black for the direct EGL child window;
  use logs and visual checks.
- Optional: monitor the rare `fork()` `EBADF` seen once in app startup, and
  remove the remaining one-line presenter-ready/resize logs if desired.
