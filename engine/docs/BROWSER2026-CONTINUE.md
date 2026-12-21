# Browser 2026 continuation hand-off

Last updated: 2026-12-13 08:50 (host time).
Purpose: continue **Browser 2026** (stock BB10 browser shell + WPE engine) in a
new conversation without repeating the dead ends.

Read this first, then `HANDOFF.md` for the older history.

---

## 0. 2026-12-13 update — Browser 2026

The product is now **Browser 2026** (`io.github.browser2026.browser`, bar
`engine/browser2026/Browser2026.bar`).  The app directory moved from
`engine/gate0` to `engine/browser2026`.

Three root causes were fixed with the stock-native REA study
(`analysis/stock-browser.md`):

1. **`weblauncher` argv[0].**  The ELF entry wrapper must exec
   `/base/usr/bin/weblauncher` with `argv[0] = "weblauncher"`.  `weblauncher`
   compares `__progname`; any other value takes the legacy delegate path and
   exits with `v1 zygote no longer supported`.  This was why the Qnx/Elf
   wrapper never booted the chrome.
2. **Touch session context.**  Each view owns a per-view `WPEDisplayBB10` and
   therefore a per-view Screen context.  The engine now creates the touch
   session on that context (`screen_create_session_type(MTOUCH_TOUCH)`,
   `ZORDER = -1`, flush), not on the service display.  The stock
   `BlackBerryPlatformScreenPrivate::createTouchInputSession` does the same.
3. **Input interposer API.**  The stock platform reads Screen input with
   `screen_get_event`, not `bps_get_event`.  `libbb10input.so` now interposes
   `screen_get_event`, forwards touches and keyboard events over UDP, and uses
   `SCREEN_PROPERTY_TOUCH_ID` as the WPE finger id.

Stability: the 2026-12-13 kernel reset on `bb10wireless` is documented in
`INCIDENT-2026-12-13.md`.  The engine is back on one shared WebProcess,
navigations are serialized, the runtime is stripped (102 MB), and the empty
global process kills are gone.  Multi-process is opt-in only.

Shipping model: the app bar is now **self-contained**.  `stage-runtime.sh`
puts `bb10-engine`, WPE libraries, child processes, ICU, CA and fonts under
`native/engine`; the ELF wrapper starts the engine as the app uid and waits for
its port.  No external runtime or root engine is needed for a product install.

Also changed:

- The page window now follows the shell's real `setGeometry` origin instead of
  being clamped to `x=0`, so tabbar/peek geometry matches the chrome.
- The bridge sends `reset` once on connect to destroy stale views from a
  previous shell process.
- Editable focus calls `virtualkeyboard_show/hide()` and emits
  `KeyboardRequestedEvent`; Screen keyboard events are dispatched to WPE.
- The install script resolves the package directory from the app id and kills
  `weblauncher`/`webkit-child-launcher` (the old `app/native/browser` patterns
  missed the ELF wrapper's process names).

The device-side test on `bb10root` is currently blocked by the phone being on
the lock screen / app grid: injected touches reach `sys.navigator` but not the
app.  A `ppsreq launcher/control` start starts the process but does not make
`sys.navigator` register/foreground it; launch Browser 2026 from the app-grid
icon for interactive tests.  Unlock the phone and bring Browser 2026 to the
foreground before judging the input path.

---

## 1. Product goal (agreed)

The final product is a **100% compatible drop-in replacement for the stock BB10
WebView engine**, not a side-by-side browser and not a bridge around the stock
engine. Gate0 is the current test rig; the drop-in `libwebkit.so` track is in
§11.

Short-term Gate0 goal: stock chrome + `weblauncher` + our `bb10-engine` (WPE
2.54.4) load pages, render them, accept input, switch/close tabs, and remain
stable enough to test on a Classic.

---

## 2. Devices and policy

| alias | address | use |
|---|---|---|
| **`bb10root`** | `169.254.0.1` (USB) | **automated testing and binary extraction**; unlocked, root, stock browser + shim test app |
| `bb10wireless` | `192.168.0.99` | Gate0 user-test device; may be unstable/die; do not rely on it for automated work |
| `bb10webkit` | `192.168.0.98` | earlier Gate0 device; use only if explicitly asked |

- User instruction: use **bb10root** for non-interactive tests and binary
  extraction. `bb10wireless` is the interactive phone when the user is present.
- Do **not** take screenshots unless asked. "Retrieve" means pull the user's
  existing `/accounts/1000/shared/camera/IMG_*.png`; never run
  `bb10-screenshot` just to inspect.
- Never `shutdown -r now`; ask for a manual power cycle.
- Notify `ntfy.sh/vought` on every deploy (`engine/scripts/notify.sh`).
- No native page fallback in `bridge.js`. No User-Agent marker.
- The phone needs `export PATH=/proc/boot:$PATH` for common shell tools.

---

## 3. Gate0 architecture as implemented

```
Gate0 bar (Qnx/WebKit app; stock chrome in a native WebView)
  chrome/index.html -> bridge.js -> browser.js (stock 671 KB shell)
    qnx.callExtensionMethod("webview.*") intercepted by bridge
      native ids (<100000) -> stock WebKit (chrome/tabbar)
      shim ids (>=100000) -> HTTP POST 127.0.0.1:8765/call -> bb10-engine
  engine WebSocket /events -> shim ids -> window.chrome.internal.webEvent
bb10-engine (separate process, root)
  WPE WebKit 2.54.4, CPU Skia, one shared WebProcess (patch 0045; single-process
  is enforced by the wrapper and the engine, multi-process is not reachable)
  one Screen child window per view in the chrome's window group
  720x690 at x=0,y=0, z-order 1; chrome native window z-order 3
```

Important facts learned the hard way:

- The stock chrome's content area is a **hole** in the chrome Screen window.
  Touches there go to the page Screen window, **not** to the chrome DOM. Chrome
  JS touch listeners never see them.
- The chrome WebView is opaque-ish/white in its own area; pages must be placed
  where the stock page window is placed. The current engine uses a child window
  in the chrome group at `x=0`; this renders.
- The shell uses `webview.jsScreenWindowHandle` + `windowAnimations` to move
  page windows during tabbar/peek. Our engine returns handle `0`, so those
  animations do not move the page. The shell can leave the page at `x=592`
  (tabbar-open geometry), which then covers/inputs over the chrome.
- The stock app's Screen context owns the app touch session. A touch session
  created in the engine process does not receive the app group's input. This is
  why engine-side BPS input has produced **zero** touch events.

---

## 4. Build environment and commands

Host: macOS, repo `/Users/alex/Documents/Browser10`.
Docker container: `bb10-wpe-dev` (BB10 cxx20 toolchain, clang 19, libc++ 19).

Key paths inside the container:

```
/cache/src/wpewebkit-2.54.4         WPE source (patched)
/cache/build/wpe-2.54.4             WPE build
/opt/bb10-wpe                       install prefix (libs, headers, pkg-config)
/opt/bb10-cxx20/bin/bb10-clang      toolchain driver
```

### Build engine service

```sh
engine/scripts/build-engine-service.sh        # -> engine/build/bb10-engine
```

### Rebuild WPE after changing `engine/platform/bb10/*`

Copy files into the container first:

```sh
docker cp engine/platform/bb10/WPEToplevelBB10.cpp \
  bb10-wpe-dev:/cache/src/wpewebkit-2.54.4/Source/WebKit/WPEPlatform/wpe/bb10/
docker cp engine/platform/bb10/WPEToplevelBB10.h \
  bb10-wpe-dev:/cache/src/wpewebkit-2.54.4/Source/WebKit/WPEPlatform/wpe/bb10/
docker cp engine/platform/bb10/WPEDisplayBB10.cpp \
  bb10-wpe-dev:/cache/src/wpewebkit-2.54.4/Source/WebKit/WPEPlatform/wpe/bb10/
docker cp engine/platform/bb10/WPEDisplayBB10.h \
  bb10-wpe-dev:/cache/src/wpewebkit-2.54.4/Source/WebKit/WPEPlatform/wpe/bb10/
docker exec -e JLEVEL=4 bb10-wpe-dev bash -lc \
  'cd /cache/build/wpe-2.54.4 && cmake --build . --target WebKit -j4 && cmake --install .'
```

Engine input smoke test (no phone UI required; clicks a link and types `ab`
through the engine API):

```sh
engine/tests/browser2026-smoke.sh bb10root 18765
```

Deploy the runtime (libraries, child processes, engine, fonts, CA bundle,
preflight) and then the app:

```sh
engine/scripts/push-wpe.sh bb10root          # or bb10wireless
engine/browser2026/build.sh                        # bumps engine/browser2026/buildid.txt
engine/browser2026/install.sh bb10root             # installs + launches Gate0
```

`push-wpe.sh` stops the app/engine, extracts the runtime to
`/accounts/1000/shared/misc/bb10-wpe`, `pathtrust`s every file, and runs
`wpe-loadcheck`. If the preflight fails, it refreshes inodes and retries; a
failed preflight means the QNX loader path is poisoned (fresh inode + pathtrust
or manual reboot).

Start the engine manually:

```sh
BB10_ENGINE_TOKEN=browser2026 BB10_ENGINE_HOST_PORT=18765 \
  engine/scripts/run-engine-service.sh bb10root
```

Ports: phone `127.0.0.1:8765`; host forwards historically `18765` (bb10root),
`18766` (bb10wireless), `18767` (bb10webkit). `deploy-all.sh` now defaults to
bb10wireless/18766; explicit host names are safer.

---

## 5. Current runtime state

- **2026-12-13:** Browser 2026 1.0.0.65 installed on **bb10root** (engine
  runtime from `push-wpe.sh`).  One `weblauncher` instance (singleton lock),
  one engine view on `about:newtab`, per-view touch session created.  The
  phone is on the home screen, so the app is running but not foreground.
- Historical Gate0 bar installed on **bb10wireless** at **0.0.1.45** (buildid 46). Bar
  includes `native/lib/libbb10input.so` and a `browser` script that exports
  `LD_PRELOAD` and execs `weblauncher`.
- The engine service on bb10wireless was last built with:
  - UDP input forwarding on `127.0.0.1:8766`
  - BPS screen input thread + engine-side touch session
  - `viewInfo`, `syncWindow`, `touch` diagnostic methods
  - per-view WPE display with the shell group
- **LD_PRELOAD is not effective in the stock app**: the stock launcher does not
  run the app's `browser` asset; it runs `weblauncher` with a fixed system
  `LD_LIBRARY_PATH` (`/base/usr/lib:/base/lib:...`). The app process env has no
  Gate0 `LD_PRELOAD` or `BB10BROWSER_ENGINE`. Do not trust descriptor `<env>`
  for loader variables.
- Engine touch session is created (`touch input session created`), but no
  `screen touch`/`forwarded touch` log lines appear when touching the page. The
  app's context owns input.
- Latest verified page render on bb10wireless: example.com in the 720x690
  content area with the stock bottom URL bar; `viewInfo` showed
  `renderCount > 0`, `screenPos=[0,0]`, `sensitivity` set by the shell.
- bb10root currently has the **drop-in ABI test app** (`Browser10 Shim Test`)
  and the shim; it is not running Gate0. See §11.

---

## 6. What works

- WPE 2.54.4 builds for BB10; JSC JIT works; HTTPS works with bundled OpenSSL
  3.5.7 and CA bundle.
- Engine service HTTP `/call`, `/state`, `/health`, WebSocket `/events`.
- Page loads/render into a Screen child window in the chrome group; snapshots
  are content-correct.
- Source/viewport rectangles now match the buffer (`SOURCE_SIZE`,
  `VIEWPORT_SIZE`), fixing blank child windows.
- WPE views stay mapped even when the shell hides a tab, so hidden-then-shown
  tabs paint. Screen window visibility is separate.
- Page windows are applied at `x=0`; shell viewport events are still reported
  with the requested x so the shell does not loop.
- `render_buffer` no longer auto-shows hidden tabs.
- `SensitivityNever`/`Always`/`Test` string mapping is correct in the platform.
- `viewInfo` exposes actual Screen properties, WPE visible/mapped/size and
  `renderCount`; use it for diagnosis.
- `bb10-screenshot` (root) can capture the real composited panel; **do not run
  it unless asked**.
- Stock chrome boots and is usable when the page window is hidden/moved away.

---

## 7. What is broken / unverified

1. **Device-side input verification is blocked by the phone state.**
   - Fixed in code: ELF wrapper + `argv[0]="weblauncher"`, `screen_get_event`
     interposer, per-view touch session, page-window coordinate mapping.
   - The `bb10root` unit is showing the lock screen/app grid. Injected taps
     reach `sys.navigator` (they launch app icons) but not Browser 2026, so the
     app -> engine path cannot be observed until the phone is unlocked and the
     app is foreground.
2. **Tabbar/peek geometry.**
   - The page window now follows the real `setGeometry` origin, so it no longer
     sits at `x=0` while the chrome animates.  The page motion is applied at the
     end of each shell viewport update, not frame-synced with the native window
     animation.  `jsScreenWindowHandle` still returns 0, so the shell does not
     include engine pages in `windowAnimations`.
3. **Chrome/page stacking.**
   - Page z-order 1, chrome z-order 3, page visible through the chrome hole.
     Do not force page sensitivity to `NEVER` in `syncWindow`; the interposer
     path depends on the page window receiving events.
4. **Multiple views / stale state.**
   - Bridge sends `reset` on connect; verify it is enough after killing the
     shell while pages are open.
   - Single-process only: the wrapper and the engine force one shared
     WebProcess and unset the multi-process variable.  Automatic WebProcess
     restart is disabled by default (`BB10_ENGINE_AUTO_RESTART=1` enables it).
   - New views start `visible=true` at 720x720 until the shell sends geometry.
5. **`captureDisplay` fails** because it uses the engine's application Screen
   context; `screen_read_display` needs a display-manager context.  Use the
   standalone `bb10-screenshot` tool instead.
6. **Implemented but not device-verified end to end:** context menu
   (`ContextMenuRequestEvent`, `handleContextMenuResponse`), dialogs
   (`DialogRequested`, asynchronous `dialogResponse`), downloads
   (`DownloadRequest/Started/Progress/Finished`, auto-save to
   `$HOME/Downloads`), find-in-page (`FindString`), and basic TLS security
   info (`PropertySecurityInfoEvent`).  Popups/new windows capture the
   `create` URL, emit `OpenWindow`, and load it into the shell-created view.
   Page windows follow the shell's `setGeometry` origin.  A bridge-side
   page-follow animation was tried and removed because the extra synchronous
   calls destabilized the chrome UI.
7. **Experimental Chrome10 app** (`engine/chrome10`) is a separate rewrite; it
   is not the product and was not finished.

---

## 8. Input delivery as implemented

The stock launcher executes the Qnx/Elf entry, not the app `browser` shell
asset.  `engine/browser2026/native/browser` therefore:

1. derives its own directory from `/proc/self/exe`,
2. sets `LD_PRELOAD=<native>/lib/libbb10input.so`,
3. execs `/base/usr/bin/weblauncher` with `argv[0] = "weblauncher"`.

`libbb10input.so`:

- interposes `screen_get_event` (the stock platform uses this, not
  `bps_get_event`) and leaves the event untouched,
- for `SCREEN_EVENT_MTOUCH_*` sends `T kind touchId x y`,
- for `SCREEN_EVENT_KEYBOARD` sends `K down keycode keyval modifiers`,
- to `127.0.0.1:8766`.

The engine:

- creates a touch session per view context (`MTOUCH_TOUCH`, `ZORDER=-1`,
  flush) and pumps `screen_get_event` on that context,
- maps touch coordinates by subtracting the page window's live
  `SCREEN_PROPERTY_POSITION`,
- dispatches pointer move/button events from `SCREEN_EVENT_POINTER` (trackpad
  and mouse) as well as touch,
- dispatches keyboard events only while the page has an editable element
  focused (`inputFocused`, set by the injected focus script),
- sends `V 1` / `V 0` to `127.0.0.1:8767`; the app-side interposer calls
  `virtualkeyboard_show/hide()` in the process that owns the keyboard session.

Markers: `/tmp/bb10input-loaded`, `/tmp/bb10input-screen-get`,
`/tmp/bb10input-last`, `/tmp/bb10input-touch`,
`/tmp/browser2026-wrapper-ran`.  Engine log lines: `touch input session
created`, `screen input thread started`, `forwarded touch`.

---

## 9. Tabbar/geometry next steps

- Measure actual window handles: `viewInfo` prints `screenPos`, `screenZ`,
  `sensitivity`, `screenVisible`.
- Options:
  1. Return a usable handle from `jsScreenWindowHandle`: not a raw
     cross-process Screen pointer; need a stable ID and bridge-side animation
     translation.
  2. Bridge intercepts `windowAnimations.animateWindowLocation` for engine
     views, applies geometry via HTTP, synthesizes the animation-finished
     event.
  3. Simpler for Gate0: hide the page window whenever `anyOverlay()`/tabbar is
     open and always apply `x=0`; accept no page slide animation.
- Verify tab create/switch/close, tabbar, peek, URL bar expand/collapse, and
  page visibility after each.

---

## 10. Known dead ends / do not repeat

- **Bridge JS touch forwarding** for page content: chrome never receives
  touches through the hole.
- **Forcing page sensitivity NEVER globally**: breaks page input and was not the
  chrome fix.
- **Engine-side BPS touch session** as the only input source: wrong Screen
  context; no events.
- **Descriptor `<env>` `LD_PRELOAD`/`LD_LIBRARY_PATH`** for the stock app:
  ignored/overridden by the launcher.
- **Qnx/WebKit app `browser` asset execution** as a way to set env: not
  executed; use Qnx/Elf wrapper.
- **`stop_loading` to finish stalled pages**: wedges the BB10 WPE view. Keep the
  synthetic-finish + WebProcess restart.
- **Auto-showing Screen windows on paint**: hidden tabs all become visible.
- **`captureDisplay`**: application context cannot `screen_read_display`.
- No reboot commands.

---

## 11. Drop-in `libwebkit.so` track (separate, do not confuse with Gate0)

This is the real product path, saved under `engine/shim/`:

- Consumer `libwebview.so.2` imports **401** `BlackBerry::WebKit` symbols
  (320 + 81 const). Stock `libwebkit.so.0.1` exports all; lists in
  `engine/shim/abi/`.
- `engine/shim/build.sh` builds a GCC 4.6.3/Dinkumware `libwebkit.so` that
  exports all 401; `check-abi.sh` reports 0 missing.
- `shim-loadcheck` loads stock `libwebview`, constructs the stock 12-byte
  `WebPage`, and `client()` returns the expected pointer.
- The ABI baseline loads in a stock app only via the `Qnx/Elf` wrapper; then the
  app reaches `weblauncher`'s child/zygote path and exits with
  `v1 zygote no longer supported`.
- Next for the drop-in track: implement real `WebPage`/`WebSettings`/
  `BackingStore` behaviour and the child/backend model; WPE behind a C
  boundary; frames into `BackingStore`; input through stock platform callbacks.
- Do not mix Gate0 engine code and shim code without a clear boundary.

---

## 12. Files that matter

```
engine/service/engine-service.cpp       API, views, watchdog, UDP input, viewInfo
engine/platform/bb10/WPEToplevelBB10.*  Screen window, buffers, source/viewport,
                                        sensitivity, render count, no auto-show
engine/platform/bb10/WPEDisplayBB10.*   Screen display/context, capture
engine/platform/bb10/bb10-input-forward.c  app-side BPS interposer (LD_PRELOAD)
engine/browser2026/native/chrome/bridge.js    shim routing, events, diagnostics
engine/browser2026/native/chrome/index.html   stock chrome DOM
engine/browser2026/native/chrome/browser.js   stock shell (do not rewrite)
engine/browser2026/native/bar-descriptor.xml  Gate0 app; Qnx/WebKit + LD_PRELOAD env
engine/browser2026/build.sh, install.sh        bar package/install/launch
engine/shim/                            drop-in libwebkit ABI baseline
engine/chrome10/                        experimental chrome rewrite (not product)
engine/scripts/push-wpe.sh              runtime deploy + pathtrust + preflight
engine/scripts/run-engine-service.sh    engine start + host port forward
docs/HANDOFF.md                         older history and root causes
docs/status.md                          detailed engine status
engine/tools/bb10-screenshot.c          panel capture (only if asked)
engine/tools/bb10-swipe.c, bb10-tap.c   root input injection for tests
```

Logs/state:

```
/tmp/bb10-engine.log                    engine stderr
/var/log/*.core                         dumper cores
/dev/shmem/slogger2/browser.<pid>        app/chrome logs
/tmp/bb10shim-loaded                    shim constructor marker (shim test)
/tmp/shimtest-wrapper-ran               Qnx/Elf wrapper marker
$D/tmp/engine-info.json                 engine port/token/pid
$D/tmp/bb10-engine-snapshot-<id>.png    WebKit snapshots
```

---

## 13. Immediate next action

### 2026-12-13: `v1 zygote` root cause found — argv[0]

The `v1 zygote no longer supported` shutdown was **not** an inherent Qnx/Elf
bypass.  `weblauncher` dispatches on `__progname`:

```
if (strcmp("weblauncher", __progname) == 0) {
    ...run the app...
} else if (argc > 4) {
    ...delegate launch...
} else {
    log("v1 zygote no longer supported");
}
```

An ELF wrapper that calls `execv("/base/usr/bin/weblauncher", argv)` passes the
app path as `argv[0]`, so it takes the zygote branch.  Set
`argv[0] = "weblauncher"` and the chrome boots normally.  Browser 2026 does
this in `engine/browser2026/native/browser.c` and now starts on `bb10root`.

This also unblocks the drop-in experiment: the shim wrapper can keep
`LD_LIBRARY_PATH=<app>/native/lib` and just fix `argv[0]`.

Next, with the phone unlocked and Browser 2026 foreground:

1. Load a page, confirm `/tmp/bb10-engine.log` shows `forwarded touch` and
   `screen touch` lines when tapping the page.
2. Verify the virtual keyboard appears on a text field and that typed keys
   reach the page.
3. Open/close the tabbar and peek; check that the page follows the chrome and
   returns to `x=0`.
4. Then implement context menu, dialogs, downloads and popups.

The historical notes below describe the pre-fix investigation.

### Historical: libwebkit shim boot test (bb10root)

- Built `engine/shim/build/libwebkit.so.0.1` with the stock GCC 4.6.3 ABI.
  `check-abi.sh` reports **0 missing** of the **401** `libwebview` imports.
- `shim-loadcheck` loads stock `libwebview.so.2`, constructs the 12-byte
  `WebPage`, and `client()` returns the supplied client.
- A `Qnx/Elf` wrapper (`engine/shimtest/native/browser.c`) that sets
  `LD_LIBRARY_PATH` and execs `weblauncher` makes the shim load inside the stock
  app (marker `/tmp/bb10shim-loaded`).
- The app then reaches `weblauncher`'s child/zygote stage and shuts down:
  `v1 zygote no longer supported`, `All WebKit threads ... shut down`.
- `weblauncher` strings show `webkit-child-launcher`, `weblauncher-webview`,
  `Child launcher ...`, and `InProcess`. The Qnx/WebKit entry provides launch
  data/child protocol that the Qnx/Elf wrapper bypasses. Next investigation:
  either find the `InProcess` launch option/flag to keep WebView in-process, or
  implement the child launcher protocol; do not assume the shim can boot the
  chrome until this is settled.

### REA finding: `InProcess` / `OutProcess` for WebView creation

REA CLI (Hopper) resolved the `InProcess` string in `stock-weblauncher`:

- string address `0xf3c44`, referenced from code at `0x5c628`.
- The decompiled function is the **`webview.create` argument parser**.
- It reads a third argument (`args[2]`):
  - `"InProcess"` -> process selector `0`
  - `"OutProcess"` -> process selector `-1`
  - otherwise -> `strtoul` (a process id)
- It then calls into `WebViewManager`.

Implication: page WebViews can be created **in-process** by passing `InProcess`
as the third argument to `webview.create`. This is a concrete lever for the
drop-in shim and for debugging the child/zygote shutdown:

- Gate0 bridge currently intercepts `webview.create` for pages, so this path is
  not used there.
- For the drop-in, the stock chrome's browser.js calls native
  `webview.create(group, 1)` with no third argument. A full drop-in cannot patch
  stock browser.js, but the option proves weblauncher supports an in-process
  WebView model; the shim/launcher integration can use it.
- For a test build, patching the app's `chrome/browser.js` create call to add
  `"InProcess"` is a valid diagnostic, not a product change.

### Delivery blocker for the drop-in (critical)

The app-private `LD_LIBRARY_PATH` model does **not** work for stock
Qnx/WebKit apps:

- The system launcher ignores the app's `browser` asset and starts
  `weblauncher`/`webkit-launcher` with a fixed environment:
  `LD_LIBRARY_PATH=/base/usr/lib:/base/lib:/proc/boot:...`
- A `Qnx/Elf` wrapper loads the shim but bypasses the Qnx/WebKit launch
  protocol. `weblauncher` then takes the child/v1 path and logs
  `v1 zygote no longer supported`, then shuts down.
- Passing `LD_LIBRARY_PATH=...` as a launcher extra is rejected:
  `start cmd environment variable ... not allowed`.
- App descriptor `<env>` is not applied to the process environment.
- `/base` is a read-only rcfs; `mount -u -w /base` fails, and a file bind
  mount is unsupported. `touch` on `/base/usr/lib` is read-only.

Conclusion for the final product: a **100% drop-in** requires one of:

1. a modified/writable system image with `/base/usr/lib/libwebkit.so.0.1`
   replaced (or symlinked to a writable path), or
2. a boot-time overlay that replaces the library before the launcher starts, or
3. a custom launcher that starts Qnx/WebKit apps with an injected loader
   environment while preserving the launch protocol.

The ABI shim is ready for such a dev image; it cannot be verified as a true
drop-in on the stock read-only OS through app-private delivery.

### Repacked stock browser attempt (2026-12-13)

Created `engine/shim-browser/`: stock `sys.browser` chrome/assets/resources.rx
repacked under a new package, bundled `native/lib/libwebkit.so.0`, and a
`Qnx/Elf` wrapper that sets `LD_LIBRARY_PATH` to `native/lib` and execs
`weblauncher`.

Result:

- Wrapper and shim load (`/tmp/shimbrowser-wrapper-ran`,
  `/tmp/bb10shim-loaded`).
- The app reaches the same `weblauncher` v1 zygote path and shuts down:
  `v1 zygote no longer supported`, `All WebKit threads ... shut down`.
- Root cause: a `Qnx/Elf` entry bypasses the Qnx/WebKit launch protocol; the
  stock `browser` asset is ignored for Qnx/WebKit apps, and the launcher
  provides `LD_LIBRARY_PATH=/base/usr/lib:...` with no app `native/lib` and no
  allowed env override.

Repacking the default browser is **not** enough on the stock read-only OS for
a true system-level drop-in, but the app-private experiment is no longer
blocked by zygote: use `argv[0] = "weblauncher"` in the wrapper.  A true
drop-in still needs the system `libwebkit.so.0.1` replaced in a writable or
overlaid `/base`, or a launcher that injects the loader path while preserving
the Qnx/WebKit launch protocol.
