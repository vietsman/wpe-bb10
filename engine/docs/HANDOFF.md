# Browser 2026 / BB10 WPE engine — hand-off

> **2026-12-13:** the product is now **Browser 2026** and the app lives in
> `engine/browser2026/` (bar `Browser2026.bar`, id
> `io.github.browser2026.browser`, token `browser2026`).  See
> `BROWSER2026-CONTINUE.md` for the current state; the historical paths and
> `Gate0` names below are kept for context.


Last updated: 2026-12-13 06:23.

**Continue with [`GATE0-CONTINUE.md`](GATE0-CONTINUE.md).** It has the current
architecture, device policy, build/deploy commands, verified state, open bugs,
the app-side input delivery experiment, and the drop-in shim track.

**Update 2026-12-12 21:00 — blank pages root-caused and fixed (engine only)**

- The blank page was **not** a crash. Two independent bugs:
  1. `webview.setVisible(false)` called `wpe_view_set_visible(FALSE)`. On this
     backend that unmaps the WPE view and stops the WebProcess producing
     frames; mapping it again does **not** restart them. The shell hides every
     new-tab page view, so every tab stayed blank after its first load.
     Fix: keep the WPE view mapped and hide/show only the **Screen** window
     (`wpe_toplevel_bb10_set_visible`). Verified with a per-view `renderCount`
     exposed in `viewInfo`: visible-from-create views paint; hidden-then-shown
     views stayed at 0 before the fix and paint after it.
     `WPEToplevelBB10::render_buffer` no longer auto-shows the Screen window on
     paint; otherwise hidden tabs would all pop to the front now that they keep
     rendering.
  2. Screen does not derive `SOURCE_SIZE`/`VIEWPORT_SIZE` from `SIZE`. A
     720x690 page window had source 720x720 and viewport 0x0. `WPEToplevelBB10`
     now sets source/viewport position and size to the buffer size.
- New diagnostics: `method=viewInfo` (actual Screen window properties, WPE
  visible/mapped/size, renderCount), `method=captureDisplay` (still uses the
  engine's application context, so it fails; use the standalone tool),
  `tools/bb10-screenshot.c` (root-only `screen_read_display` panel capture),
  and `BB10_ENGINE_TRACE_CALLS=1` to log every engine call.
- The engine and bar were redeployed to **bb10wireless** on 2026-12-12 21:47;
  bar **0.0.1.37**, engine pid **53293296**, host port **18766**. Verified with
  a panel capture: `https://example.com/` renders in the 720x690 content area
  with the stock bottom URL bar visible (`engine/build/panel-wireless2.png`).
- PPS `msg::start` starts the app but does not reliably foreground it — tap the
  Browser10 Gate0 icon (the app grid may stay in front).

**Hand-off state — read this first**

- Device in use: **bb10wireless** (192.168.0.99), fresh runtime/app install 2026-12-13.
- Installed Gate0 bar: **0.0.1.39** (fresh runtime and app data), launched; engine pid **98992368**, host port **18766**.
- Stacking in this build: pages **above** the chrome (shell z-order 1), **no**
  transparency CSS, page windows forced **insensitive** (`SCREEN_SENSITIVITY_NEVER`).
- **The user reports that nothing appears on screen and that the app crashed
  after this launch.** That is unresolved: no new core was found, the engine was
  alive, and the visible failure was not diagnosed before hand-off.
- Last build the user described as partially working: **0.0.1.27** (pages below
  the chrome, no CSS). Chrome worked, single-tab pages loaded, multi-tab went
  about:blank (the watchdog bug, since fixed).
- The load-finish fix is verified at engine/event level (see §8), not yet
  confirmed on screen.

This document is the fastest way to take over. Read sections 1–3 first, then 9
(open problems) and 12 (next steps).

---

## 1. What this project is

A **WPE WebKit 2.54.4** WebView engine for BlackBerry 10 (QNX 6.6, ARMv7),
running as a **separate headless-ish service process** with an HTTP control /
state API and a WebSocket event stream. The stock BB10 browser shell ("Gate0")
talks to it through a JavaScript bridge injected into the shell's chrome page.
Page webviews (`webview.create(..., 1)`) are created **in the engine**, rendered
into Screen child windows that join the chrome's window group.

The goal is a browser engine usable for testing and, later, for other Cascades
apps — **not** the stock WebKit.

The user's hard requirements:

- **No native fallback for page webviews.** If the engine fails, fail visibly.
  (Removed; the bridge now throws for page calls. Do not reintroduce.)
- **No User-Agent marker** (an earlier `Browser10WPE/2.54.4` token was rejected;
  do not re-add).
- **Notify on every deploy** to `https://ntfy.sh/vought` (`engine/scripts/notify.sh`).
- **Focus on `bb10webkit`** right now; deploy only there unless told otherwise.
- Report findings as soon as they are known while working.
- Never run `shutdown -r now` on the phones (hangs boot). Ask for a manual power
  cycle if a reboot is needed.

---

## 2. Devices / SSH access

Three SSH aliases. **They are different devices** even though BB10 reports the
same default hostname on some of them. Do not dedupe by hostname (that mistake
cost hours).

| alias | address | notes |
|---|---|---|
| `bb10root` | `169.254.0.1` (USB) | first device; older build |
| `bb10wireless` | `192.168.0.99` | second device; older build |
| **`bb10webkit`** | **`192.168.0.98`** | **the device the user tests**; current build |

All are Classics (square 720×720). Root SSH works with keys. Shell commands on
the phone need `export PATH=/proc/boot:$PATH` for common tools.

`engine/scripts/deploy-all.sh` currently defaults to **`bb10webkit` only**.
Pass host names or set `BB10_HOSTS` to widen.

---

## 3. Build environment

- Host: macOS, repo at `/Users/alex/Documents/Browser10`.
- Docker container: `bb10-wpe-dev` (image: BB10 cxx20 toolchain, clang 19.1.7,
  libc++ 19; see `engine/docker/`). Runs linux/386 under emulation on arm64.
- WPE source: `/cache/src/wpewebkit-2.54.4` (patched; see `engine/patches/`).
- WPE build: `/cache/build/wpe-2.54.4` (`cmake --build . --target WebKit`,
  `cmake --install .`).
- Install prefix in container: `/opt/bb10-wpe` (libs, headers, pkg-config).
- Toolchain driver: `/opt/bb10-cxx20/bin/bb10-clang[++]` (target flags + static
  libc++/libc++abi/libunwind; TLS emulated via `__emutls_*`).

Dependency scripts (already built): `build-icu.sh`, `build-openssl.sh` (OpenSSL
3.5.7, static), `build-glib.sh` (glib/gobject/gio/gmodule 2.80.5), `build-libsoup.sh`
(3.4.4), `build-glib-networking.sh` (OpenSSL GIO TLS module), `build-graphics.sh`
(Skia/CPU), `build-wpe.sh`.

Patch set (important): `0034-qnx-ipc-launch.patch` (QNX DGRAM IPC + 1 MiB
buffers), `0044-qnx-wpe-platform-bb10.patch` (BB10 display/toplevel/view),
`0045-qnx-single-web-process.patch` (one shared WebProcess for all views).
Patches 0001–0019 are JSC/ARM JIT work. See `engine/docs/status.md` for details.

---

## 4. Runtime on the phone

Root: `/accounts/1000/shared/misc/bb10-wpe` (writable shared volume; `/opt` is
read-only).

```
$D/bb10-engine                     service binary
$D/lib/...                         glib, gobject, gio, gmodule, soup, nghttp2,
                                   psl, WPEWebKit, gio/modules/libgioopenssl.so
$D/libexec/wpe-webkit-2.0/         WPEWebProcess, WPENetworkProcess
$D/share/icu/icudt76l.dat
$D/etc/fonts/fonts.conf
$D/etc/ssl/certs/ca-certificates.crt
$D/tmp/engine-info.json            {"port","token","pid"} written at startup
```

Required environment (see `engine/scripts/run-engine-service.sh`):

```
LD_LIBRARY_PATH=$D/lib:/base/usr/lib:/lib
GIO_EXTRA_MODULES=$D/lib/gio/modules          # or HTTPS says "TLS support is not available"
SSL_CERT_FILE=$D/etc/ssl/certs/ca-certificates.crt
WEBKIT_EXEC_PATH=$D/libexec/wpe-webkit-2.0
WEBKIT_INJECTED_BUNDLE_PATH=$D/lib/wpe-webkit-2.0/injected-bundle
WEBKIT_SKIA_ENABLE_CPU_RENDERING=1
ICU_DATA=$D/share/icu
FONTCONFIG_FILE=$D/etc/fonts/fonts.conf
HOME=$D  TMPDIR=$D/tmp
BB10_ENGINE_PORT=8765  BB10_ENGINE_TOKEN=gate0token  BB10_ENGINE_INFO=$D/tmp/engine-info.json
```

Ports: engine listens on `127.0.0.1:8765` on the phone. Host forwards used:
`18767` for bb10webkit, `18765` for bb10root, `18766` for the next host. Token:
`gate0token` (the Gate0 bar passes `BB10BROWSER_ENGINE=127.0.0.1:8765:gate0token`).

**Every executable/lib must be `pathtrust`ed** (`/proc/boot/pathtrust !<path>`)
before first load. Deploy regular files, not symlinks. A refused executable
mapping poisons the loader path (see §10.1).

---

## 5. Components and data flow

```
Gate0 bar (Qnx/WebKit entry)
  └─ chrome page: native WebView running index.html + browser.js + bridge.js
       ├─ qnx.callExtensionMethod override (bridge.js)
       │    ├─ native ids (<100000): pass through to stock WebKit extensions
       │    └─ page ids (>=100000): HTTP POST to the engine
       ├─ engine events (WebSocket /events) translated to shim ids and emitted
       │   on wp.core.events
       └─ transparency CSS + (currently) chrome/page stacking rules

bb10-engine (separate process)
  ├─ SoupServer: /health, /state, /call, /events (WebSocket)
  ├─ WebKitWebView per view (ids 1,2,3,...), one shared WebProcess
  └─ WPEPlatform BB10 display/toplevel: one Screen child window per view,
     joined to the chrome's Screen window group, positioned by setGeometry
```

### Shim ids

Engine view ids start at 1. The bridge maps them to shims starting at
**100000** (`shimToEngine`, `engineToShim`) so page ids never collide with the
chrome id (1). The shell sees shims everywhere (create return, Created event,
tab ids). Events from the engine are rewritten to shims before dispatch.

### Chrome/page Screen windows

The engine creates a `SCREEN_CHILD_WINDOW` per view, joins the group name the
shell passes (the chrome's group), sets position/size from the shell, and draws
via shared-memory WPE buffers (CPU Skia).

**Stacking in 0.0.1.35 (not confirmed on screen):** pages use the shell's
requested z-order **1 (above the chrome)**. The shell sets the chrome WebView
background to **opaque white**:

```js
qnx.callExtensionMethod("webview.setBackgroundColor", iris.chromeId, 16777215);
```

A page below the chrome therefore can never show through; the transparency-CSS
experiment (0.0.1.33) was based on a wrong assumption and has been removed.
The page window is 720×690; the chrome's 30 px navbar strip at the bottom is
outside it, and the shell resizes the page window when the URL bar expands
(setGeometry is forwarded). Page windows are forced to
`SCREEN_SENSITIVITY_NEVER` so the native chrome always receives touch/trackpad
even though the page is visually above it.

The user reports that with this build **nothing appears on screen and the app
crashed** after launch. Not diagnosed. Do not assume this stacking works.

### Engine API (HTTP)

`POST /call` (form/query params) or `GET /call?method=...`:

- params: `method`, `token`, `id` (or `arg0`), `arg1`, `arg2`, ...
- responses: plain text; errors start with `ERR`.
- `method=webview.foo` is equivalent to `method=foo`.

Implemented methods (grouped):

- lifecycle: `create` (params `group`, `type`), `destroy`, `delete`,
  `destroyIfNotRejectedByUser`
- navigation: `load`/`loadURL`/`loadUrl`, `loadHtml`/`loadStringWithBase`,
  `loadString`, `reload`, `stop`, `goBack`, `goForward`
- geometry/state: `setGeometry`, `setVisible`, `setFocus`/`assignFocus`/`setActive`,
  `getState`/`state`, `getViewport`/`viewport`/`contentRectangle`, `getTitle`,
  `getUrl`/`getLocation`, `canGoBack`/`canGoForward`, `getHistoryList`,
  `historyPosition`/`setHistoryPosition`, `clearHistory`/`clearBackForwardList`
- content: `findString`, `executeJavaScript` (returns a result id; result arrives
  as the `JavaScriptResult` event), `snapshot`/`getSnapshot` (writes a PNG under
  `$D/tmp/bb10-engine-snapshot-<id>.png` and returns the path), `setBackgroundColor`,
  `setZoom`/`animateZoomBy`, `scrollPosition`, `scale`, `setUserAgent`/`userAgent`
- events: `setPropertyChangedEventsEnabled`, `setAllPropertyChangedEventsEnabled`,
  `setPropertyChangedEventEnabled`, `setWebEventsEnabled`, `setWebEventEnabled`,
  `eventNames`
- chrome-facing (implemented for the shell): `setZOrder`/`zOrder` (Screen z-order),
  `setSensitivity` (Screen sensitivity TEST/ALWAYS/NEVER), `setDevicePixelRatio`
  (stored), `setEnableConsoleLogging` (console-to-stdout),
  `setAllowWebInspection` (developer extras), `createTouchInputSession`/
  `destroyTouchInputSession`, `setEnableInputNotifications`, `setCanFocusOffscreen`,
  `setAlwaysShowKeyboardOnFocus`, `setMouseTriggerBox` (stored/no-op),
  `jsScreenWindowHandle` (returns "0"), `sensitivity`, `zOrder`, `pageType`,
  `suggestedFilename`, `isScreenReaderEnabled`
- `log` (engine logs `client log: <value>`; used by the bridge for diagnostics)
- unknown methods: accepted as **no-ops** and logged once as
  `bb10-engine: no-op method <name>` (the shell calls many optional
  `webview.*` methods; throwing aborted its handlers and broke the chrome).

`GET /state` returns `{"views":[{id,url,title,loading,progress,canGoBack,
canGoForward,x,y,width,height,visible,focused}]}`.
`GET /health` returns `{"ok":true,"pid":...,"views":N}`.
`WS /events?token=...` emits events such as `Created`, `Destroyed`, `Focus`,
`Title`, `LoadProgress`, `DocumentLoadStarted/Committed/Finished/Failed`,
`JavaScriptResult`, property/web events.

---

## 6. Repository layout (what matters)

```
engine/
  service/engine-service.cpp        service + API + watchdog + view management
  platform/bb10/WPEDisplayBB10.cpp  Screen context/display, (no touch pump now)
  platform/bb10/WPEToplevelBB10.*   Screen window per view: create/join group,
                                    buffers, position/visible, z-order, sensitivity,
                                    set/get z-order, PPM dump
  platform/bb10/WPEViewBB10.cpp     frame commit/render path
  gate0/native/chrome/index.html    stock chrome page
  gate0/native/chrome/browser.js    stock shell JS (minified, do not rewrite)
  gate0/native/chrome/bridge.js     OUR bridge (shims, routing, events, CSS)
  gate0/native/bar-descriptor.xml   Qnx/WebKit entry, env BB10BROWSER_ENGINE=...
  gate0/build.sh                    package the bar (increments buildid.txt)
  gate0/install.sh                  install via PPS + launch + notify
  scripts/push-wpe.sh               deploy runtime, trust libs, preflight
  scripts/run-engine-service.sh     start engine + host port forward + preflight
  scripts/deploy-all.sh             per-host deploy (defaults bb10webkit only)
  scripts/notify.sh                 ntfy.sh/vought notification
  scripts/build-loadcheck.sh        build wpe-loadcheck (links the runtime libs)
  tools/wpe-loadcheck.c             runtime preflight (constructors of all libs)
  docs/status.md                    detailed status/history
  docs/headless-service.md          API and deployment reference
  docs/HANDOFF.md                   this file
WebKit-BB10/                        reference WebKit source (BB10 extensions,
                                    WebSettings, viewport, etc.)
```

Gate0 package: id `io.github.browser10.gate0.testRel_ser10_gate04359551b`
(display name "Browser10 Gate0"). Installed files: `/apps/<id>/native/...`;
app data: `/accounts/1000/appdata/<id>/` (app -> /apps/<id>). Engine log:
`/tmp/bb10-engine.log` on the phone. Current installed bar on bb10webkit:
**0.0.1.35** (buildid 36). Engine pid at hand-off: **61997290**.

---

## 7. Build / deploy / run cookbook

Build engine service:

```sh
engine/scripts/build-engine-service.sh      # -> engine/build/bb10-engine
```

Rebuild WPE after changing `engine/platform/bb10/*` (copy files into the
container first!):

```sh
docker cp engine/platform/bb10/WPEToplevelBB10.h  bb10-wpe-dev:/cache/src/wpewebkit-2.54.4/Source/WebKit/WPEPlatform/wpe/bb10/
docker cp engine/platform/bb10/WPEToplevelBB10.cpp bb10-wpe-dev:/cache/src/wpewebkit-2.54.4/Source/WebKit/WPEPlatform/wpe/bb10/
docker cp engine/platform/bb10/WPEDisplayBB10.cpp bb10-wpe-dev:/cache/src/wpewebkit-2.54.4/Source/WebKit/WPEPlatform/wpe/bb10/
docker exec -e JLEVEL=4 bb10-wpe-dev bash -c 'cd /cache/build/wpe-2.54.4 && cmake --build . --target WebKit -j4 && cmake --install .'
```

Build the preflight / bar:

```sh
engine/scripts/build-loadcheck.sh
engine/gate0/build.sh          # -> engine/gate0/Browser10Gate0.bar, bumps version
```

Deploy runtime + install app (notifies ntfy.sh/vought):

```sh
engine/scripts/push-wpe.sh bb10webkit
engine/gate0/install.sh bb10webkit
# or both, one host only by default:
engine/scripts/deploy-all.sh
```

Start/restart the engine by hand:

```sh
BB10_ENGINE_TOKEN=gate0token BB10_ENGINE_HOST_PORT=18767 \
  engine/scripts/run-engine-service.sh bb10webkit
```

Talk to it:

```sh
curl -s http://127.0.0.1:18767/health
curl -s 'http://127.0.0.1:18767/state?token=gate0token'
curl -s -X POST http://127.0.0.1:18767/call -d 'method=create&token=gate0token'
curl -s -X POST http://127.0.0.1:18767/call \
  -d 'method=load&id=1&token=gate0token' --data-urlencode 'arg1=https://example.com/'
curl -s 'http://127.0.0.1:18767/call?method=getTitle&id=1&token=gate0token'
curl -s 'http://127.0.0.1:18767/call?method=snapshot&id=1&token=gate0token'
```

Launch the app without reinstalling:

```sh
ssh bb10webkit '{ echo "msg::start"; \
  echo "dat::io.github.browser10.gate0.testRel_ser10_gate04359551b,ORIENTATION=0"; \
  echo "id::$$"; } | /base/usr/bin/ppsreq /pps/services/launcher/control?wait'
```

Kill the app before launch/deploy (stale instances keep old JS in memory and
made new builds look uninstalled):

```sh
ssh bb10webkit 'export PATH=/proc/boot:$PATH; \
  for p in $(pidin ar | awk "\$2 == \"app/native/browser\" || \$2 == \"/bin/webkit-launcher\" {print \$1}"); \
  do slay -f $p; done'
```

Useful logs/state:

```
/tmp/bb10-engine.log        engine stderr (watchdog lines, no-op methods, destroy)
/var/log/*.core             dumper cores (engine/loadcheck crashes)
$D/tmp/bb10-engine-snapshot-<id>.png
/accounts/1000/shared/camera/IMG_*.png   device screenshots (user takes these)
```

Pull screenshots: `scp 'bb10webkit:/accounts/1000/shared/camera/IMG_xxx.png' .`

---

## 8. What currently works (verified)

- Engine builds, deploys, starts; HTTPS works (bundled OpenSSL 3.5.7 negotiates
  TLS 1.3 with the CA bundle and GIO modules).
- Headless and windowed modes; one Screen window per view joins the chrome group.
- Page loads in a tab render (snapshots show full pages).
- Stalled loads (progress > 0.35, no change for 6 s) are reported **finished**
  to the shell without stopping WebKit. Subsequent navigations on such a view
  restart the shared WebProcess and then load — verified sequence:
  `example -> whatis -> example -> reload` all completed.
- Hidden tabs no longer trigger the 0.1 stall termination (they are throttled by
  WebKit); a process restart reloads all views. 3-view test: active tab stayed
  loaded, hidden tabs kept content, no restart storm.
- Tab-close requests reach the engine (`destroy id=N`, `destroying view N`).
  Calls for an already-destroyed shim now return `OK` instead of throwing, so
  the shell's `Destroyed` handler chain is not aborted.
- Optional chrome methods are implemented/no-oped with logging instead of
  erroring; the chrome's JS no longer aborts on them.
- **Load-finish is fixed at the engine level and verified with a WebSocket
  probe** (`engine/tools/wsprobe.py`): a page stalling at 47.8 % produces
  `PropertyLoadProgressEvent 100.0` followed by `DocumentLoadFinished`, and the
  view state becomes `loading=false, progress=1.0`. The bug was that the
  watchdog only armed for views seen idle; every new tab starts loading before
  the first tick, so it was never armed. It now arms on the first progress
  change, and applies to hidden tabs too.
- Tab-close: the engine receives `destroy id=N` and destroys the view; calls
  for an already-destroyed shim return OK (see §10.5).
- Deploy tooling: slay before deploy, per-host ports, `deploy-all.sh` (host
  isolated), deploy notifications, runtime preflight (`wpe-loadcheck`).

## 9. What is broken / unverified at hand-off

1. **App crash / blank screen on 0.0.1.35 (unresolved, highest priority).** The
   user reports that nothing appears on the device screen and that the app
   crashed after the 0.0.1.35 launch. At hand-off the engine was running
   (`61997290`), `app/native/browser` processes existed, and no new core was in
   `/var/log`; the failure was not reproduced or diagnosed. Do not assume the
   latest build is usable.
2. **Visual stacking is contradictory.** Pages must be above the chrome because
   the chrome background is opaque white (§10.9), but the user's earlier
   "chrome works / pages load" state was with pages forced below (0.0.1.27).
   The navbar is in the chrome's 30 px strip and the shell resizes pages when
   the URL bar expands; whether that works with the engine window has not been
   verified on screen.
3. **No page touch/scroll input.** The page window is now forced insensitive;
   all touch/trackpad goes to the native chrome. Page content cannot be scrolled
   or clicked until touch forwarding exists (chrome JS -> engine `touch` -> WPE).
4. **Page loads can still stall at 0.1** (navigation never starts), usually after
   a process restart or when a hidden tab is throttled. Recovery terminates the
   visible/focused stuck view's WebProcess and reloads all views (12 s threshold,
   20 s cooldown), taking ~15 s.
5. **`jsScreenWindowHandle` returns 0**, so shell animations that move windows by
   Screen handle (tabbar/peek) cannot move the engine window.
6. **Input-related optional methods are bookkeeping only**:
   `createTouchInputSession`, `setEnableInputNotifications`,
   `setMouseTriggerBox`, `setCanFocusOffscreen`, `setAlwaysShowKeyboardOnFocus`.
   `setSensitivity` is real at Screen level (currently forced to NEVER) and
   `setDevicePixelRatio` is stored only.
7. **Unknown methods are no-ops** (logged once). grep the engine log for
   `no-op method` to see what the shell still asks for.
8. **Stale app instances / stale engine views** accumulate across launches. Kill
   all `app/native/browser` + `webkit-launcher` before launching, and destroy
   leftover engine views.
9. **The chrome's real z-order is unknown.** The shell's chrome id is 1 and it
   sets `chromeZOrder = 3`; `webview.zOrder(1)` could not be probed (a bridge
   probe never logged). Do not guess stacking again; measure it.
10. **`dumpPpm` is misleading**: it reads the Screen window and returns black or
    white when the window is not composited/visible, even if WebKit has the full
    page. Always compare with the WebKit `snapshot` (which is content-correct).

---

## 10. Root-cause log — do not repeat these

### 10.1 "libgobject crashes the loader" was a poisoned pathtrust path
Symptom: every process loading libgobject died in `ldqnx` `lookup_global`
(offset 0x1b1cc in libc), before `main`; hello-world linking gobject reproduced.
Cause: a refused `PROT_EXEC` mapping is cached by the QNX loader against the
path. Replacing the library with a **fresh inode** and `pathtrust` again clears
it. Fix: `push-wpe.sh` replaces every runtime lib and re-trusts, runs the
`wpe-loadcheck` preflight, retries with a gobject-specific refresh, and fails
loudly if still poisoned. `run-engine-service.sh` preflights before starting.
Rebooting also clears it, but do not issue reboot commands.

### 10.2 Native fallback hid every engine failure
The bridge used to catch errors and call the stock WebKit. Pages "worked" while
the engine was dead. Page calls now throw; do not add a fallback.

### 10.3 `stop_loading` wedges a BB10 WPE view
Calling `webkit_web_view_stop_loading()` to finish a stalled load leaves the
view unable to start another navigation (0.1 forever). The fix is synthetic
finish (never stop) + process restart before the next navigation on a stalled
view. Do not reintroduce stop-based finishing.

### 10.4 Hidden tabs at 0.1 blanked every tab
The watchdog terminated the shared process for hidden background tabs sitting at
0.1, which blanked all views to about:blank. Only visible/focused views may
trigger termination; after termination reload all views (cooldown 20 s).

### 10.5 Exceptions during event dispatch broke the shell
`webview.delete(shim)` is called by the shell from its Destroyed handler. The
bridge had already deleted the shim→engine mapping, so the call threw inside
the event dispatch and aborted the remaining handlers (tab never removed).
Calls for an unknown shim now return `OK`.

### 10.6 z-order experiments
- Pages at 1, chrome presumably 3 but effectively below → chrome unusable.
- Forcing pages to −1 without transparency → chrome worked, page invisible
  behind the opaque chrome content background.
- Current: pages at −1 + transparent chrome content CSS (unverified).

### 10.7 Device aliases are not duplicates
`bb10root` = 169.254.0.1 (USB), `bb10webkit` = 192.168.0.98. They both reported
`BLACKBERRY-976E` and once the same WiFi IP, so an earlier dedupe skipped the
device the user was testing. Deploy scripts now default to bb10webkit only and
never dedupe.

### 10.8 UA marker was rejected
A `Browser10WPE/2.54.4` UA suffix was added for verification and removed on
request. Do not re-add unless asked.

### 10.9 The chrome WebView background is opaque white
The stock shell sets `webview.setBackgroundColor(iris.chromeId, 16777215)`
(0xFFFFFF). Any attempt to show an engine page *below* the chrome window will
show white, no matter what CSS is injected. The transparency-CSS experiment
(0.0.1.33) cannot work for this reason; pages must be above the chrome or the
native chrome WebView must be made transparent natively (not attempted).

### 10.10 The load-finish watchdog never armed for new tabs
It armed only after seeing a view **not** loading. Every tab is created and
starts loading before the first watchdog tick, so freshly created tabs were
never armed and the synthetic finish never ran — the "page never finishes"
bug. Fixed by arming on the first progress change. Verified with
`engine/tools/wsprobe.py`: `PropertyLoadProgressEvent 100.0` +
`DocumentLoadFinished`.

### 10.11 Hidden views have no painted Screen frame
A page loaded while its window is hidden renders in WebKit (snapshot has
content) but the Screen buffer can remain the initial white/black frame, so
switching to that tab shows a blank page. A one-pixel resize on show
(`wpe_view_resized`) was added to force a paint; it is **unverified on screen**.
Do not assume it works.

### 10.12 Do not trust `dumpPpm` for page content
`dumpPpm` reads the Screen window buffer. It returns black/white when the window
is not composited (wrong group, hidden, or before a frame), even when the WebKit
snapshot of the same view is a full page. Use `snapshot` for content, `dumpPpm`
only for what the Screen buffer actually holds.

---

## 11. Constraints / user preferences (important)

- Focus on **bb10webkit**. Do not deploy to bb10root/bb10wireless unless asked.
- Do not kill the user's session without reason; if a deploy needs a restart,
  say so. They are testing on the device.
- Notify `ntfy.sh/vought` on every version deploy (already wired in
  `push-wpe.sh` and `install.sh`; call `notify.sh` for manual pushes).
- No native page fallback; no UA marker.
- Never `shutdown -r now`; ask for a manual power cycle.
- Explain findings as they happen.
- The chrome must be usable for any page-engine testing; it is the control.

---

## 12. Next steps (recommended order)

The user has stopped testing for this session and asked for this hand-off. Be
conservative: do not deploy more experimental builds without confirming the
baseline on screen.

1. **Diagnose the 0.0.1.35 crash/blank first, before any new feature.**
   - Check `/var/log/*.core` (dumper), `slog2info` (crash/launcher messages),
     `pidin ar` for the app/`webkit-launcher`, engine `/health` and `/state`.
   - Confirm which app instance is on screen: kill every `app/native/browser`
     and `webkit-launcher`, launch once, verify exactly one instance.
   - Do not interpret engine snapshots as on-screen evidence.
2. **Re-establish a known-good on-screen baseline, then move one step at a
   time.** The last build the user called partially working was **0.0.1.27**
   (pages forced below the chrome, no transparency CSS, no sensitivity forcing,
   no overlay hooks). Reconstruct that configuration if necessary and have the
   user confirm pages are visible and the chrome works. Then re-apply one fix at
   a time (load-finish, destroyed-noop, multi-tab watchdog) with the user
   testing after each.
3. **Settle the chrome/page stacking with a measurement**, not guesses:
   - Find a way to read the chrome window's z-order (`webview.zOrder(1)` from
     the chrome's JS, logged to the engine via `method=log`).
   - Decide: pages above the chrome (visible, chrome in the 30 px strip and
     resized on URL-bar expansion) or native transparency (needs native work).
4. **Page input forwarding** once pages are visible and the chrome works:
   - Add capture-phase touch/mouse listeners in the bridge over the content
     area; POST to an engine `touch` method with coordinates/ids.
   - Dispatch into WPE from the main loop (per-view map; the old Screen pump
     crashed in `g_ptr_array_set_size`, see §9.3).
5. **Tab lifecycle parity:** verify create/switch/close with the user; the
   engine destroy + idempotent delete fix is in 0.0.1.31+; instrument the
   shell's `Destroyed` chain if a tab remains.
6. **Chrome z-order/window animations:** `jsScreenWindowHandle` returns 0;
   implementing real handle semantics may be required for tabbar/peek parity.
7. **Consider per-view WebProcess** (revert patch 0045) to isolate stalls once
   the basics work; the single process was chosen before the 1 MiB IPC buffers.
8. Port remaining optional methods whose semantics are known from
   `WebKit-BB10`, and document those with no WPE 2.54 equivalent.

---

## 13. Quick sanity checklist after any deploy

```sh
ssh bb10webkit 'export PATH=/proc/boot:$PATH; pidin ar | grep bb10-engine'
curl -s http://127.0.0.1:18767/health
curl -s 'http://127.0.0.1:18767/state?token=gate0token'
ssh bb10webkit 'tail -30 /tmp/bb10-engine.log'
```

Signs of trouble:
- engine not in `pidin` → loader/pathtrust; run `push-wpe.sh` (preflight) or
  reboot manually.
- `load stalled at 0.100; restarting web process` repeating → hidden/visible
  stall; check visibility flags and the 20 s cooldown.
- `no-op method X` → the shell wants X; implement it if it matters.
- views with empty URL and progress 1.0 → stale views from earlier instances;
  destroy them (`method=destroy&id=N`).
