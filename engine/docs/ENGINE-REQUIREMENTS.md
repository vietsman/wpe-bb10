# Engine requirements

Everything the WPE WebKit engine needs in order to work on a BlackBerry 10
device. Verified on the Classic (720x720, MSM8960 + Adreno A225, BB10 10.3.3).
Anything marked **MUST** has broken the engine at least once when missing.

## 1. Target device and OS

- BB10 phone, QNX kernel (`armle`), Screen API (`libscreen`), OpenGL ES 2.0,
  BPS for events. Verified on QNX 6.6 with a QNX 8.0 userland.
- The engine is a 3-process WebKit2 layout: UI process (`bb10-engine`),
  `WPEWebProcess`, `WPENetworkProcess` (about 190 MB code+data in total; a
  merge into fewer processes was measured at only ~20 MB saved and needs deep
  patches, so it is not done).
- The display must be awake (`SCREEN_PROPERTY_POWER_MODE`). A sleeping display
  returns black captures no matter what the engine posts.

## 2. Build requirements

- Host: Linux x64 with Docker (this project uses a Fedora build machine).
- Toolchains, both from the BB10 Native SDK:
  - `qcc` with GCC 4.6.3 (C++98) or 4.8.3 (gnu++11) for Cascades/Qt 4.8 code;
  - `bb10-cxx20` (clang 19 + libc++/libc++abi/libunwind 19.1.7) for modern
    native C/C++ (the engine helper tools).
- Sources: **WPEWebKit 2.54.4** with the BB10 patch series. The patches that
  the engine depends on for correctness:
  - `0044` BB10 WPE platform backend
  - `0045` single web process
  - `0046` ARM 32-bit DFG JIT
  - `0047` ARM 32-bit null ArrayProfile
  - `0048` JIT enabled by default
  - `0049` EGL default display on QNX
  - `0050` assembled GL interface for Skia's GPU context
  - `0051` swap-chain shared memory on QNX
- Build dependencies (all built for BB10): glib 2.80.5, libsoup 3.4.4, ICU,
  OpenSSL, nghttp2, libpsl, woff2, fontconfig, sqlite, libxml2.
- **MUST NOT** trim the ICU data. A trimmed data file (31.9 MB → 16.5 MB) made
  the WebProcess crash at startup.
- CMake + Ninja build in `/cache/build/wpe-dfg`, install prefix
  `/opt/bb10-wpe`.
- FTL JIT is not available on 32-bit ARM; baseline JIT + DFG is the maximum.

## 3. Phone runtime layout

Runtime root `$D = /accounts/1000/shared/misc/bb10-wpe`:

| Path | Contents |
|---|---|
| `$D/bb10-engine` | UI process / HTTP API |
| `$D/lib/libWPEWebKit-2.0.so*` | engine library |
| `$D/libexec/wpe-webkit-2.0/WPEWebProcess` | web process |
| `$D/libexec/wpe-webkit-2.0/WPENetworkProcess` | network process |
| `$D/lib/wpe-webkit-2.0/injected-bundle` | injected bundle |
| `$D/lib/gio/modules` | GIO modules (TLS) |
| `$D/share/icu` | ICU data |
| `$D/etc/fonts/fonts.conf` | font config |
| `$D/etc/ssl/certs/ca-certificates.crt` | TLS roots |
| `$D/tmp` | TMPDIR, writable |

- **MUST** keep all three `libWPEWebKit-2.0` names (`so`, `so.1`, `so.1.11.7`)
  as the same library - the loader resolves through the versioned name.
- `$D/lib/libEGL.so.2 -> /base/usr/lib/libEGL.so.1` and
  `$D/lib/libGLESv2.so.2 -> /base/usr/lib/libGLESv2.so.1` symlinks are needed.
- **MUST** run `/proc/boot/pathtrust` on every deployed executable and
  library, or the loader refuses to execute them.
- Deploy with `shim/deploy-usb.sh` (runs inside the build container, pushes
  over USB SSH to `bb10root`). It swaps files via `.tmp` + `mv` so a partial
  copy cannot leave a truncated library (this happened once).

## 4. Required environment (start-engine-usb.sh)

```
LD_LIBRARY_PATH=$D/lib:/base/usr/lib:/lib
GIO_EXTRA_MODULES=$D/lib/gio/modules
SSL_CERT_FILE=$D/etc/ssl/certs/ca-certificates.crt
WEBKIT_EXEC_PATH=$D/libexec/wpe-webkit-2.0
WEBKIT_INJECTED_BUNDLE_PATH=$D/lib/wpe-webkit-2.0/injected-bundle
ICU_DATA=$D/share/icu
FONTCONFIG_FILE=$D/etc/fonts/fonts.conf
HOME=$D
TMPDIR=$D/tmp
GRAPHICS_ROOT=/base/usr/lib/graphics/msm8960
ADRENO=A225
BB10_ENGINE_PORT=8765
BB10_ENGINE_TOKEN=<token>
```

Optional knobs (read by the code):

| Variable | Effect | Default |
|---|---|---|
| `BB10_ENGINE_AUTO_RESTART` | restart WebProcess after crashes | off |
| `BB10_PAGE_CACHE` | WebKit page cache | on (stock) |
| `BB10_PRESENT_QUAD` | enable per-view direct quad presenter (WebProcess Screen child window + EGL quad); `0` uses the SHM fallback | on |
| `BB10_WEBVIEW_GROUP` / `BB10_WEBVIEW_ID` | attach to an existing view | - |
| `BB10_INPUT_PORT` | UDP touch port | 8766 |
| `BB10_START_URL` | load a URL at startup | - |
| `BB10_SCREEN_WIDTH` / `BB10_SCREEN_HEIGHT` / `BB10_WIDTH` / `BB10_HEIGHT` | override screen metrics | measured |
| `BB10_ENGINE_HEADLESS` / `BB10_USE_HEADLESS` | no on-screen window | off |
| `BB10_ENGINE_MAX_VIEWS` | view limit | - |
| `BB10_ENGINE_TRACE_CALLS` | log every API call | off |
| `JSC_gcMaxHeapSize` / `JSC_maxHeapSizeAsRAMSizeMultiple` | JSC heap caps | default (a 64 MB cap was measured as no win) |

## 5. GPU requirements

- Adreno GPU on QNX: `GRAPHICS_ROOT=/base/usr/lib/graphics/msm8960` and
  `ADRENO=A225` **MUST** be set, otherwise EGL fails and the WebProcess aborts
  (`Could not create default EGL display: EGL_NOT_INITIALIZED`).
- EGL 1.4 display via `PlatformDisplayDefault` (patch 0049).
- Skia's GPU context is created from an assembled GLES interface
  (eglGetProcAddress + dlsym, patch 0050).
- **Direct quad presentation (verified 2026-12-24, criterion 3 PASS):** the
  WebProcess renders into an FBO-backed texture with Skia, creates a Screen
  child window in the app's window group and an EGL window surface on the
  Skia context's own EGL config/context, draws the texture with a full-screen
  quad (`presentQuad()` in `AcceleratedSurface.cpp`), then calls
  `eglSwapBuffers` + `screen_post_window` and restores the previous
  surfaces/context. In this mode `didRenderFrame()`/`sendFrame()` skip
  `glReadPixels`, and `WPEToplevelBB10::render_buffer()` skips the CPU copy
  and UI post (the IPC frame-done / buffer-release cycle still runs).
  - **Per-view state:** each `AcceleratedSurface` has its own presenter;
    `AcceleratedBackingStore` sends position/size/z-order/visibility/group from
    the active `WPEToplevelBB10` via `AcceleratedSurface::SetQuadState` IPC, and
    `WPEToplevelBB10` emits `quad-state-changed` on geometry changes. Views
    without a window group fall back to the SHM path.
  - **Foreground only:** `screen_post_window` returns `rc=0` only while the
    app is the foreground window group; background/locked gives `-1/EBUSY`.
  - **Adreno traps:** do not create a VBO with `glBufferData` on the Skia
    context (it makes `eglDestroyContext` crash with SIGSEGV in
    `OpenGLES20.so`); use a client-side vertex array and call
    `glBindBuffer(GL_ARRAY_BUFFER, 0)` first because Skia leaves a buffer
    bound. Use the Skia context's own EGLConfig/surface.
  - **Resize/teardown:** geometry changes recreate the EGL surface/buffers;
    presenter destroyed on compositor teardown (`destroyQuadPresenter`).
  - The root `screen_read_display` capture returns black for the direct EGL
    child window; verify with logs + human look.
  - Sources: `engine/direct-rendering/` and
    `engine/platform/bb10/WPEToplevelBB10.{h,cpp}`.
- Fallback shared-memory path remains available (`BB10_PRESENT_QUAD` off):
  the WebProcess reads the FBO back with `glReadPixels` (`GL_RGBA` only;
  `GL_BGRA` returns black), swizzles into the BGRA `ShareableBitmap`, and the
  UI process copies it into its Screen window and posts it. The readback must
  happen in `sendFrame`, not `didRenderFrame`.
- The first frame **MUST** be presented even with an empty damage set
  (`m_presentedOnce`); otherwise the window stays black.
- Cross-process `eglShareImageQNX` handles do not work; there is no DMA-BUF
  in this stack.

## 6. Screen / window model

- A Screen window group must be owned by an app process that creates it. The
  engine joins that group by name when a view is created (`group=...`).
- The page window is an **independent window above the app window** in the
  same group. Hiding the app window (`SCREEN_PROPERTY_VISIBLE=0`) does not
  hide the page - verified.
- Window and touch coordinates are 1:1 with the screen in pixels
  (engine touch (100,200) arrived as exactly (100,200)); no rotation
  transform is applied - verified with a corner pattern.
- A geometry change **MUST NOT** destroy/recreate the Screen buffers
  unnecessarily: new buffers are zeroed and leave the window black until the
  next full frame.
- Apps installed under `/apps/.../native/` cannot be exec'd from a root
  shell (`Operation not permitted` even after `pathtrust`); they are launched
  through the navigator (drive the UI with `bb10-swipe` if needed).

## 7. Processes and ports

| Process | Role | Ports |
|---|---|---|
| `bb10-engine` | UI process, HTTP API | TCP 127.0.0.1:8765 (token auth) |
| `bb10-engine` | touch input | UDP 127.0.0.1:8766 (`T kind id x y`) |
| app-side keyboard listener | virtual keyboard control | UDP 127.0.0.1:8767 (`V 1` / `V 0`) |
| `WPEWebProcess` | rendering/JS | - |
| `WPENetworkProcess` | networking | - |

- Engine log: `/tmp/bb10-engine.log` (inside the device).
- API calls: `GET /call?method=...&token=...` (create, loadURL, setGeometry,
  setVisible, touch, key, executeJavaScript, ...), `GET /health`,
  `GET /state`.

## 8. App integration requirements

- The app process owns the Screen group and the touch session
  (`SCREEN_EVENT_MTOUCH_TOUCH`); it forwards touches to UDP 8766 and key
  events to the engine. `platform/bb10/bb10-input-forward.c` implements this
  as an `LD_PRELOAD` library for weblauncher.
- Focus reporting: the engine injects a small script that reports input
  focus; on focus it emits `V 1`, on blur `V 0`. The app-side listener calls
  `virtualkeyboard_show()/hide()`. The Classic has a physical keyboard, so
  this only matters for touch-only models (Z10/Z30/Leap/Passport).
- Key events reach the focused page (`method=key` typed `q` into an input;
  the page showed `value=q`).
- Animations run continuously through the compositor (a CSS-animated box
  advanced between captures 1 s apart).

## 9. Deployment and verification

Working commands (from the build container):

```
docker exec bb10-wpe-dev sh /tmp/deploy-direct.sh          # deploy runtime
docker exec bb10-wpe-dev sh /tmp/start-engine-usb.sh 8765   # start engine
```

From a host: `ssh -f -N -L 18776:127.0.0.1:8765 <phone>` then
`curl http://127.0.0.1:18776/health`.

Acceptance checks, in order:

1. `wpe-loadcheck` prints `webkit 2.54.4 soup 3.4.4 glib 2.80.5`.
2. `/health` returns `{"ok":true,...}`.
3. A corner-pattern page in a grouped view shows TL red, TR green, BL blue,
   BR yellow on the panel (`docs/evidence/direct-render-corners.png`).
4. A touch at (100,200) arrives in the page as (100,200)
   (`docs/evidence/touch-100-200.png`).
5. An injected `q` types into a focused input (`docs/evidence/key-q.png`).
6. A CSS animation advances between two captures 1 s apart.
7. `didRenderFrame` / `sendFrame` alone prove nothing visible - only a
   panel capture or a human look does.

## 10. Known limits and decisions

- No FTL JIT (32-bit ARM).
- Cross-process GPU buffer sharing unavailable. Direct presentation works
  through a per-view WebProcess-owned Screen child window + EGL quad post
  (criterion 3 PASS, see 5); the shared-memory path remains the fallback for
  `BB10_PRESENT_QUAD=0` or views with no window group. Snapshot API still
  reads the SHM buffer (stale in quad mode) and needs a separate path if used.
- Page cache: stock default kept (a controlled re-measure showed no memory
  difference); `BB10_PAGE_CACHE=0` opts out.
- ICU data trim reverted (instability); JSC heap cap rejected (no win).
- The engine was killed externally on a shared phone; only stop processes
  this project started.
