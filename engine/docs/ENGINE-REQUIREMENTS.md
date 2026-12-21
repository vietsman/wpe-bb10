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

## 3. Artifact locations

Development tree on this Mac (`/Users/alex/Documents/Browser10/engine`):

| Path | Contents |
|---|---|
| `service/`, `platform/bb10/`, `debugapp/`, `tools/` | engine and helper sources |
| `patches/` | the BB10 patch series (0041-0051) |
| `.cache/src/wpewebkit-dfg` | WPEWebKit 2.54.4 source tree, patched (2.0G) |
| `.cache/build/wpe-dfg` | CMake/Ninja build tree (6.4G) |
| `.cache/prefix` | install prefix counterpart of `/opt/bb10-wpe` (207M) |
| `build/` | built binaries: `bb10-engine`, the device tools, `wpe-loadcheck`, `WPEWebProcess-dfg`, `WPENetworkProcess-dfg`, `stock-*` reference libraries |
| `docs/` | design notes, this document, `docs/evidence/` verified captures |
| `shim/` | deploy and start scripts (run inside the build container) |

Build machine (`alex@192.168.0.20`): the same tree is synced to
`~/wpe-bb10/engine`. Container `bb10-wpe-dev` mounts it at `/engine`, and the
cache at `/cache/src`, `/cache/build`, `/opt/bb10-wpe`.

Published copies: repo `wpe-bb10` (docs, patches, tools, shim), and the
runtime on the phone (`$D`, see the next section).

## 4. Phone runtime layout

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

## 5. Required environment (start-engine-usb.sh)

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
| `BB10_NO_DIRECT` | opt out of direct rendering | direct on |
| `BB10_WEBVIEW_GROUP` / `BB10_WEBVIEW_ID` | attach to an existing view | - |
| `BB10_INPUT_PORT` | UDP touch port | 8766 |
| `BB10_START_URL` | load a URL at startup | - |
| `BB10_SCREEN_WIDTH` / `BB10_SCREEN_HEIGHT` / `BB10_WIDTH` / `BB10_HEIGHT` | override screen metrics | measured |
| `BB10_ENGINE_HEADLESS` / `BB10_USE_HEADLESS` | no on-screen window | off |
| `BB10_ENGINE_MAX_VIEWS` | view limit | - |
| `BB10_ENGINE_TRACE_CALLS` | log every API call | off |
| `JSC_gcMaxHeapSize` / `JSC_maxHeapSizeAsRAMSizeMultiple` | JSC heap caps | default (a 64 MB cap was measured as no win) |

## 6. GPU requirements

- Adreno GPU on QNX: `GRAPHICS_ROOT=/base/usr/lib/graphics/msm8960` and
  `ADRENO=A225` **MUST** be set, otherwise EGL fails.
- EGL 1.4 display via `PlatformDisplayDefault` (patch 0049).
- Skia's GPU context is created from an assembled GLES interface
  (eglGetProcAddress + dlsym, patch 0050).
- Direct rendering (default for grouped views): the **WebProcess owns a
  Screen window** in the app's window group, creates an EGL window surface
  directly on it, renders with the GPU and presents with
  `eglSwapBuffers` / `eglPostSubBufferNV` (damage). No cross-process buffer
  transport and no CPU copy is involved - this is the zero-copy path.
- The first frame **MUST** be presented even with an empty damage set
  (`m_presentedOnce`); otherwise the window stays black.
- Cross-process `eglShareImageQNX` handles do not work; there is no DMA-BUF
  in this stack. Direct rendering is the supported design.

## 7. Screen / window model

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

## 8. Processes and ports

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

## 9. App integration requirements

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

## 10. Deployment and verification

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

## 11. Known limits and decisions

- No FTL JIT (32-bit ARM).
- Cross-process GPU buffer sharing unavailable; direct rendering instead.
- Page cache: stock default kept (a controlled re-measure showed no memory
  difference); `BB10_PAGE_CACHE=0` opts out.
- ICU data trim reverted (instability); JSC heap cap rejected (no win).
- The engine was killed externally on a shared phone; only stop processes
  this project started.
