# Direct quad presentation (criterion 3: PASS, 2026-12-24)

Current BB10 direct-rendering source snapshot for WPE WebKit 2.54.4.
These files are the exact sources of the verified `libWPEWebKit` build
(md5 `7f8b959399bad7609f948958cbaf90ec`) and are tracked here because the
build tree under `engine/.cache/` is gitignored.

## What it does

- WebProcess renders the page with Skia into an FBO-backed texture.
- `presentQuad()` creates one Screen child window in the view's window group
  and an EGL window surface on the Skia context's EGL config, then blits the
  FBO texture with a client-side vertex array (no VBO), calls
  `eglSwapBuffers` and `screen_post_window`, and restores the previous
  context/surfaces.
- With `BB10_PRESENT_QUAD` enabled:
  - `RenderTargetSHMImage::didRenderFrame()` and `sendFrame()` do **not**
    call `glReadPixels`; `sendFrame()` still sends the frame message so the
    existing IPC frame-done / buffer-release loop keeps the compositor running.
  - `WPEToplevelBB10::render_buffer()` returns before allocating/copying into
    UI Screen buffers and does not post a UI window (`quad path active,
    skipped CPU copy/post`).
- **Foreground requirement:** `screen_post_window` succeeds (`rc=0`) only
  while the app is the foreground window group. In background/locked state it
  returns `-1` with `errno=16` (`EBUSY`), which is benign; frames resume on
  foreground.

## Files (copy into `.cache/src/wpewebkit-dfg/` for rebuild)

| File | Destination under `Source/WebKit/` |
|---|---|
| `AcceleratedSurface.h/.cpp` | `WebProcess/WebPage/CoordinatedGraphics/` |
| `AuxiliaryProcessMain.h` | `Shared/` |
| `ProcessLauncherGLib.cpp` | `UIProcess/Launcher/glib/` |
| `WPEToplevelBB10.cpp` | `WPEPlatform/wpe/bb10/` (also mirrored in `engine/platform/bb10/`) |

Build (inside `bb10-wpe-build`):

```sh
cd /cache/build/wpe-dfg && ninja -j4 WebKit WebProcess
```

## Test/runtime switches

| Variable | Effect |
|---|---|
| `BB10_PRESENT_QUAD=1` | enable direct quad presentation (`0` = off; app toggle file `/tmp/bb10-debug-BB10_PRESENT_QUAD`) |
| `BB10_QUAD_STAGE=1..5` | bisect: 1 create window/buffers/EGL, 2 +makeCurrent/restore, 3 +draw, 4 +swap, 5 +post/restore (app toggle `/tmp/bb10-debug-BB10_QUAD_STAGE`) |
| `BB10_QUAD_PART=1..4` | creation bisect only (app toggle `/tmp/bb10-debug-BB10_QUAD_PART`) |
| `BB10_QUAD_SOLID=1` | diagnostic: draw solid magenta instead of sampling texture |

## Verified evidence (blackberry-9395)

- libWPEWebKit md5 `7f8b959399bad7609f948958cbaf90ec`;
  `Browser10Self.bar` md5 `f191d388254ef6ea3fa96712b90c636e`.
- Foreground alternating red/green/blue page: user visually confirmed
  "app is foreground and flashing"; logs show `BB10 quad stage=5 post rc=0
  errno=0`, `sendFrame skipping glReadPixels`, `quad path active, skipped CPU
  copy/post`, 0 bitmap dumps, 0 UI render/post lines, 0 fatal signals.
- 5-minute animation soak: +444 `post rc=0` frames (537 total), 0 fatal,
  0 bitmap dumps, 0 UI copy/post; app and WebProcess alive.
- Root `screen_read_display` captures return black for the directly posted
  EGL child window; use logs and visual confirmation for panel evidence.

## Known remaining engine work

- Per-view `QuadPresenter` (currently one static 720x720 window, zorder 6);
  geometry/position/zorder/visibility per view for tabs and chrome+page.
- Presenter lifecycle cleanup (destroy EGL surface/context/Screen window and
  GL program on page/WebProcess teardown), group-change handling.
- Remove/gate diagnostics (`web-start`, spawn fd logs, per-frame quad stage
  logs, `/tmp` PPM dumps, `BB10_QUAD_SOLID/PART`, stack-scan fatal handler).
- Make quad the default path with an explicit fallback; remove stale
  `BB10_WEBKIT_SINGLE_PROCESS` env; monitor intermittent `fork()` EBADF.
- Scroll/video/high-FPS soak and tests on other resolutions/devices.
