# Status

> **2026-12-13:** the product is now **Browser 2026** and the app lives in
> `engine/browser2026/` (bar `Browser2026.bar`, id
> `io.github.browser2026.browser`, token `browser2026`).  See
> `BROWSER2026-CONTINUE.md` for the current state; the historical paths and
> `Gate0` names below are kept for context.


> **Taking over? Read [`HANDOFF.md`](HANDOFF.md) first.** It has the device
> map, current build/state, root causes, open problems and next steps.

## Phone

`bb10wireless` (192.168.0.99) is the Classic:

```
QNX BLACKBERRY-C1A2 8.0.0 2018/02/21-10:54:19EST MSM8960_V3.2.1.1_N_CLASSICNA_Rev:11 armle
```

CPU flags: `swp half thumb fastmult vfp edsp thumbee neon vfpv3`. The root SSH key
(`~/.ssh/id_rsa4x`) works; `pathtrust` and `/dev/shmem` work.

## Proven on the phone

- C++20 `std::thread`/`std::string`, static libc++: `bb10-hello-thread pid=... ptr=4`.
- `mmap(PROT_READ|PROT_WRITE|PROT_EXEC)` + `msync(MS_INVALIDATE_ICACHE)` + ARM and
  Thumb2 generated code: all return 42 (`docs/m1-jit-probe.md`).
- ICU 76.1 cross build: `icu=BLACKBERRY status=U_ZERO_ERROR`.

## JSC 2.54.4

Built with `PORT=JSCOnly`, `ENABLE_JIT=ON`, `ENABLE_DFG_JIT=OFF`, `ENABLE_C_LOOP=OFF`,
`ENABLE_FTL_JIT=OFF`, `ENABLE_WEBASSEMBLY=OFF`, `-mthumb`, ICU 76.1. The first build
produced a working `jsc` (12 MB) that ran on the Classic, but JIT-on and JIT-off timings
were identical: `PlatformEnable.h` forces JIT/DFG off for every `USE_JSVALUE32_64`
target, regardless of the CMake option, and `jitEnabledByDefault()` is `isAddress64Bit()`.

Patch 0011 re-enables the baseline JIT for QNX ARM only. Modern WebKit's 32-bit baseline
JIT is otherwise unmaintained, so patches 0016–0025 remove the 64-bit-only pieces and keep
the remaining bad paths on the LLInt (see the table). Functions containing indexed stores
(`op_put_by_val`) are deliberately not JIT-compiled until that codegen path is fixed.

Measured on the Classic (`--useBaselineJIT=true --thresholdForJITAfterWarmUp=1`):

```
JIT on : work 10369 ms, fib 3649 ms, typed 2173 ms  checksum 64101421440
JIT off: work 14200 ms, fib 8425 ms, typed 2195 ms  checksum 64101421440
```

`tests/jit-stress.js` passes with the JIT on and off (same results): strings, regexp,
objects, arrays, typed arrays, closures, Map/Set, try/catch, recursion and GC churn.

Patches:

| Patch | Reason |
|---|---|
| 0001 | QNX ARM JIT/DFG defaults, system malloc, C loop off |
| 0002 | QNX I-cache flush (`msync`) |
| 0003 | QNX `pthread_setname_np` and FPSCR denormal fix |
| 0004 | QNX no capstone (release tarball omits it) |
| 0005 | QNX `StackBounds` via `/proc`, not `__stacksize` |
| 0006 | generic `MemoryFootprint` on QNX |
| 0007 | offlineasm `globaladdr` uses the ELF GOT path on QNX |
| 0008 | QNX ARM `MachineContext` registers (SP/FP/PC/arg/wasm/LLInt) |
| 0009 | generic memory-pressure hold-off callback |
| 0010 | static ICU link order (`i18n`, `uc`, `data`) |
| 0011 | re-enable JIT/DFG for QNX ARM despite `JSVALUE32_64` |
| 0012 | JIT header includes (`Atomics.h`, `CCallHelpers.h`) |
| 0013 | guard the 64-bit BigInt helper out of 32-bit builds |
| 0014 | `ScriptExecutable` include needed by the 32-bit build |
| 0016 | 64-bit-only `ArrayLengthStore` hole store guarded out |
| 0017 | baseline JIT only on QNX ARM (superseded by 0011 final patch) |
| 0018 | drop DFG sources from the build when the DFG is disabled |
| 0019 | include `JumpTable.h` in `CodeBlockInlines.h` for the 32-bit JIT |
| 0021 | include `DFGJITCode.h` in `JITInlineCacheGenerator.cpp` when DFG is off |
| 0022 | 32-bit megamorphic getter stubs and DFG-only OSR fuzz guard |
| 0023 | keep 32-bit typed array element access on the generic path |
| 0024 | never emit 32-bit typed array element IC code |
| 0025 | do not JIT functions with `op_put_by_val` (32-bit indexed store bug) |
| 0026 | compile WTF's WPE-platform sources for QNX |
| 0027 | headless EGL native display cast for QNX |
| 0028 | surfaceless EGL `EGL_DEFAULT_DISPLAY` cast in WebCore |
| 0029 | drop QNX `libintl.h` `printf` macros after `gi18n-lib.h` (clobbers `WTF::PrintStream::printf`) |
| 0031 | honour `WEBKIT_EXEC_PATH` in release builds (child processes live on the writable volume) |
| 0032 | guard the libdrm fourcc check in `AcceleratedBackingStore` when libdrm is off |
| 0033 | QNX-only extra/ordered static link libraries (`WPE_QNX_LINK_LIBRARIES`) |
| 0034 | QNX IPC: `SOCK_DGRAM` socketpairs with 1 MiB send/receive buffers; direct `fork`+`execv` child launch with the socket on fd 3 (GIO's QNX spawn closes fds) |
| 0035 | skip the web process shared EGL display when CPU rendering is requested |
| 0039 | scrollbar painter tolerates a missing shared display and uses the pointer-returning shared-display API |
| 0040 | log the caller when `PlatformDisplay::sharedDisplay()` has no display |
| 0041 | force `AcceleratedSurface` onto the CPU path when no shared display exists |
| 0042 | default `AcceleratedCompositingEnabled` to false for QNX |
| 0043 | WPE preferences do not force accelerated compositing on QNX |
| 0044 | `ENABLE_WPE_PLATFORM_BB10`: Screen display/toplevel/view/screen backend, CMake and `WebKit_PRIVATE_LIBRARIES` wiring |
| 0045 | QNX keeps every `WebKitWebView` in one WebProcess (single-web-process mode) |

## WPE 2.54.4 on the phone (G1)

`libWPEWebKit-2.0.so` (96 MB), `WPEWebProcess` and `WPENetworkProcess` build for
ARMv7/Thumb2 and run on the Classic. The G1 host (`tests/headless-snapshot.c`)
loads inline HTML and saves a 720x720 PNG (`build/headless.png`): heading,
paragraph and an orange block all render with Skia CPU raster through
WPEPlatform's headless display.

Deployment details that the runtime depends on:

- Runtime under `/accounts/1000/shared/misc/bb10-wpe`; `WEBKIT_EXEC_PATH` points
  at its `libexec` (patch 0031) because `/opt` is a read-only rcfs.
- Every shared library and child binary must be `pathtrust`ed **before its first
  load**; a failed load poisons that path until reboot, so `push-wpe.sh` replaces
  symlinks with real files and trusts them.
- ICU was built with file-based data packaging (`libsicudata.a` is only a stub);
  deploy `share/icu/icudt76l.dat` and set `ICU_DATA`.
- Fonts come from `/base/usr/fonts/font_repository`; a device `fonts.conf` and a
  writable font cache are deployed.
- CPU mode: `WEBKIT_SKIA_ENABLE_CPU_RENDERING=1`; there is no usable EGL display
  on BB10 (`eglGetDisplay` fails), so the UI and web processes avoid the shared
  display entirely.


The first `jsc` ran on the phone via `/root/bb10-jsc` + `pathtrust`, with
`icudt76l.dat`; JIT-on and JIT-off both produced the same checksum and ~15 s for the
20M-iteration loop.

## Dependencies (2.54.4 engine)

Installed in `/opt/bb10-wpe` with `bb10-cxx20`:

| Library | Version | State |
|---|---|---|
| ICU | 76.1 | static, runs on phone |
| libffi / pcre2 | 3.4.6 / 10.44 | static |
| GLib/GIO/GObject | 2.80.5 | shared |
| libxml2 / SQLite | 2.13.5 / 3.46.1 | static |
| nghttp2 / libpsl / libsoup3 | 1.62.1 / 0.21.5 / 3.4.4 | shared |
| OpenSSL | 3.5.7 | static, no-asm, no-module |
| FreeType / HarfBuzz / Fontconfig | 2.13.3 / 9.0.0 / 2.15.0 | static |
| libwebp / libepoxy / libxkbcommon | 1.4.0 / 1.5.10 / 1.7.0 | static |
| brotli / woff2 | 1.1.0 / 1.0.2 | static |
| libjpeg-turbo / libpng | 3.0.4 / 1.6.43 | static |
| glib-networking | 2.80.0 | shared module (`libgioopenssl.so`) |

## Headless WebView service (G3, 2026-12-12)

`engine/service/engine-service.cpp` is the product entry point. It owns WPE
2.54.4, a BB10 virtual screen and a 60 Hz vblank source, and exposes:

- `POST /call`, `GET /state`, `GET /health` on `127.0.0.1:8765`;
- `ws://127.0.0.1:8765/events` with the stock shell's event names.

Verified on the Classic through a host SSH tunnel:

- `create` returns a view id; no view is pre-created at startup.
- `loadHtml` reaches `loading=false`, `progress=1.0`, `title` set and
  `DocumentLoadFinished`.
- `snapshot` writes a 720x720 PNG per view
  (`$TMPDIR/bb10-engine-snapshot-<id>.png`); the rendered "Event test" frame was
  inspected.
- WebSocket events observed: `Created`, `PropertyLocationEvent`,
  `PropertyLoadProgressEvent` (`10.0` -> `100.0`), `DocumentLoadStarted`,
  `DocumentLoadCommitted`, `DocumentLoadFinished`, `PropertyTitleEvent`.
- Multi-view: 3/3 runs with two pre-created views and 2/2 runs with three views
  created at 1 s and 4 s reached `progress=1.0`. Views created from an HTTP
  handler and loaded there also complete.
- Two WebProcesses and missing `DidFinishLoad` were the failure mode. Patch 0045
  puts all views in one WebProcess; patch 0034's 1 MiB datagram buffers prevent
  the remaining load-finish message loss.
- After a manual power cycle, the whole runtime was deployed to the standard
  path with `push-wpe.sh bb10root` and re-verified with
  `engine/tests/service-smoke.py`: create, load, state, snapshot and the
  WebSocket event stream all pass. Two additional views loaded concurrently
  (`Multi 0`, `Multi 1`) and both reached `progress=1.0`; per-view snapshots
  were written. Event filtering with `setAllPropertyChangedEventsEnabled(false)`
  plus `["Title"]` / `["DocumentLoadFinished"]` produced only those events.
- A wrong token is rejected with HTTP 403 on `/call` and `/state`; `/events`
  closes the socket.

The API, event payloads, environment and deployment steps are documented in
`docs/headless-service.md`.

## Gate 0: stock shell bridge (2026-12-12)

`engine/gate0/` repacks the stock `sys.browser` 10.3.3 chrome with
`native/chrome/bridge.js` loaded before `browser.js`. The app installs beside
the stock Browser as `Browser10 Gate0` (package
`testRel_ser10_gate04359551b`, version 0.0.1.5).

Verified on the Classic:

- Chrome booted to "ready for user input" in 0.224 s.
- `webview.create(group, 1)` returned shim id 100000; the engine view is
  headless (no native page view).
- Sync calls observed: `setBackgroundColor`, `loadURL`, `setGeometry`,
  `setVisible`, `setActive` -> `OK`. The engine viewport settled at 720x690
  without the earlier feedback loop.
- Events injected through `window.chrome.internal.webEvent`: `Created`,
  `LocationChange`, `PropertyLocationEvent`, `PropertyLoadProgressEvent`,
  `PropertyViewportEvent`, `PropertyVisibleEvent`, `Focus`,
  `DocumentLoadCommitted/Finished/Failed`, `PropertyTitleEvent`,
  `JavaScriptResult`.
- Loading `<title>Browser10 Gate 0</title>` into the engine view updated its
  title to `Browser10 Gate 0`; the stock chrome receives the title event.
- The chrome id is 1; page shim ids start at 100000, so the shell's native
  chrome/tabbar calls never collide with an engine view.
- App logs: `slog2info | grep 'browser\.'`; build/install:
  `engine/gate0/build.sh` and `engine/gate0/install.sh`.

Known Gate 0 limits: the page is offscreen (Gate 1 adds the Screen window);
`about:newtab` is a shell page and reports a WPE load failure; popups, dialogs,
downloads, TLS UI, VKB and input routing are not implemented yet.

## Gate 1 (visual): Screen window in the chrome group (2026-12-12)

Windowed mode is now the service default (`BB10_ENGINE_HEADLESS=1` keeps the
old offscreen tests).  The bridge passes the stock shell's
`webview.applicationWindowGroup(1)` through `create`; the service puts the
`WPEToplevelBB10` page window in that group, z-order 1, and applies the
shell's `setGeometry` position/size.

Verified on the Classic:

- `tls.support` and `whatismybrowser.com` rendered as real HTTPS pages in the
  content area, with the stock bottom URL bar on top (`engine/build/gate1-shot*.png`).
  The page window buffer also dumps correctly with `dumpPpm` ("Gate 1 Screen").
- The page window is a `SCREEN_CHILD_WINDOW` in the chrome group; the chrome
  hole reveals it.  The bridge hides the engine view for the shell's
  `about:newtab` pseudo-URL, so WPE's "The URL can't be shown" page no longer
  covers the chrome new-tab page.
- The engine stays alive with the stable no-touch-pump build (health `views:1`,
  no crash in `/tmp/bb10-engine.log`).

HTTPS was initially broken in our engine: GIO had no TLS backend path and no
CA bundle, so HTTP worked but every HTTPS page showed GIO's "TLS support is not
available". The full pages seen earlier were the stock native fallback. The fix
is now part of the standard start/deploy:

- `GIO_EXTRA_MODULES=$DEST/lib/gio/modules` loads `libgioopenssl.so`;
- `SSL_CERT_FILE=$DEST/etc/ssl/certs/ca-certificates.crt` supplies the CA bundle;
- `push-wpe.sh` deploys the CA bundle.

With both set, our engine renders `https://example.com/` ("Example Domain") and
the full WhatIsMyBrowser page (`engine/build/classic-whatis-engine.png`), not a
TLS error.

**Touch/input is not wired yet.**  A first Screen `screen_get_event` pump
dispatched touch/pointer events into WPE, but it crashed the engine with
SIGSEGV.  The crash resolved to GLib's `g_ptr_array_set_size` in the pump's
view registry/weak-ref code; that registry has been removed.  The stable build
has no input pump; pages render, but touch scrolling/keyboard do not reach the
engine.  The next step is a safer input path (dedicated Screen event thread +
main-loop queue, then dispatch, then VKB/IME).

The Gate0 bridge no longer falls back to native for page views: a failed
engine create/page call throws instead of silently using the stock WebKit.
This makes an engine failure obvious (blank/error tab) rather than looking
like a working browser.  Only the stock chrome/tabbar remain native.

## Blank page root cause and fix (2026-12-12)

Two engine bugs made every page tab blank after it finished loading:

1. Hiding a tab (`webview.setVisible(false)`) called
   `wpe_view_set_visible(FALSE)`. On the BB10 backend that unmaps the WPE view
   and the WebProcess stops producing frames; mapping it again does not restart
   them. The shell hides every new-tab page view, so the first load stayed
   blank. The engine now keeps the WPE view mapped and hides/shows only the
   Screen child window. `renderCount` in `viewInfo` proves the difference.
2. The Screen child window kept `SOURCE_SIZE 720x720` and
   `VIEWPORT_SIZE 0x0` for a 720x690 buffer. `WPEToplevelBB10` now sets the
   source/viewport rectangles to the buffer size.

Verified on `bb10wireless` with `engine/tools/bb10-screenshot.c`: the
composited panel shows example.com in the content area with the stock URL bar.
Do not reintroduce the paint-time auto-show in `render_buffer`; hidden tabs
keep rendering now and would all become visible.

## Next

1. Gate 1 input: a safe Screen touch/pointer path (dedicated event thread or
   notification source, queue to the main loop), verify scrolling and taps.
2. VKB/IME and physical keyboard/trackpad.
3. Gate 2: dialogs, downloads, TLS/security UI, popups and the remaining
   `webview.*` methods.

Do not reboot the Classic with `shutdown -r now`; it can hang at boot. Deploy
with the runtime stopped, or ask for a manual power cycle.

## Loader/pathtrust failure mode (fixed 2026-12-12)

A deploy or reboot can leave a runtime library whose executable mapping was
refused once.  The QNX loader caches that refusal against the path, so every
later process dies in `ldqnx` (`lookup_global`) with SIGSEGV before `main`.
This looked like a libgobject/glib bug but was a refused `PROT_EXEC` mapping:
copying each library to a fresh inode and calling `pathtrust` again fixes it.

`push-wpe.sh` now deploys `wpe-loadcheck` (links glib, gobject, gio, libsoup
and libWPEWebKit) and runs it after deployment; on failure it refreshes every
library inode and re-trusts, then fails loudly if the path is still poisoned.
`run-engine-service.sh` runs the same preflight before starting the engine.

## Native fallback removed

The Gate0 bridge no longer falls back to the stock BB10 WebKit for page
webviews.  `webview.create(..., 1)` and every page call either reach the
engine or throw (the exception is rethrown, not swallowed).  Only the app's
own chrome UI (the WebWorks entry page and the type-0 tabbar window) still
uses native WebKit; it never loads web content.

## Load stall watchdog

A page whose load never completes (e.g. whatismybrowser.com stops at 0.477)
can wedge the shared WebProcess when the user navigates away: the next
navigation sits at progress 0.1 with the document still `about:blank`, and
every later load in every view hangs.  The service now samples each view every
second; a load stuck at <=0.35 with no progress for 12 s terminates the
WebProcess, waits 2 s and reloads every view's last requested URL.  Recovery
takes ~13 s and the tab comes back loaded.  Pages above 0.35 already have
content on screen and are not touched.

## Deploying to every device

`scripts/deploy-all.sh` builds the bar once and deploys the runtime plus the
Gate0 app.  It currently defaults to **bb10webkit only**; pass hosts or set
`BB10_HOSTS` to deploy to `bb10root`/`bb10wireless` as well.  Each host is independent: an unreachable or
failing device is reported, the others are still deployed.  Host aliases that
resolve to the same phone (hostname + 192.168 address) are detected and only
deployed once.

Both `push-wpe.sh` and `gate0/install.sh` now `slay` the running app
(`app/native/browser`, `webkit-launcher`) and engine processes before touching
files or launching.  Without that, an old process keeps the previous
`bridge.js` in memory and hides the newly installed build.

A fresh runtime extraction can also leave `libgobject-2.0.so.0` refused even
after the general library refresh, so `push-wpe.sh` runs the preflight up to
four times, refreshing all libraries and replacing gobject with a fresh
inode + `pathtrust` between attempts.  `deploy-all.sh` deploys every host
independently (bb10root, bb10wireless, bb10webkit — even when two aliases are
the same phone) and never lets one failure stop the others.
