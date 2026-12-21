# STATE

Sole developer: autonomous loop. Update after every result.

## Current phase
Phase 2 - core chrome: functionally verified on device via the self-test
(visual parity unverified - the panel capture is black, see HUMAN.md).

## Current task
Phase 3 - menus, dialogs, screens (settings, bookmarks, history, downloads, find).

## Device / build facts
- USB phone reachable from the build container: `ssh bb10root` (from inside `bb10-wpe-dev`).
- Build machine: `alex@192.168.0.20`, wake with Wake-on-LAN (34:5a:60:57:5a:87).
- Runtime on the phone: `/accounts/1000/shared/misc/bb10-wpe`.
- Brochure shell: `$D/brochure-shell`; chrome files: `$D/brochure-chrome`.
- Logs: `$D/shell-run.log`, `$D/engine-run.log`.

## Working commands
Build the shell (on the build machine):
```
rsync -a engine/app/ alex@192.168.0.20:~/wpe-bb10/engine/app/
ssh alex@192.168.0.20 'docker exec bb10-wpe-dev bash /engine/app/build.sh'
```
Build the engine (WebKit lib + child processes):
```
engine/scripts/remote-build.sh /engine/scripts/build-wpe-final.sh
```
Deploy engine + run a phone test (scheme|html|data|file):
```
ssh alex@192.168.0.20 'docker exec bb10-wpe-dev sh /engine/scripts/deploy-debug-engine.sh scheme'
```
Deploy shell + run a phone test:
```
ssh alex@192.168.0.20 'docker exec bb10-wpe-dev sh /engine/scripts/deploy-shell.sh scheme'
```
If the build machine is asleep, prefix with `engine/scripts/remote.sh` (WoL + wait).

## Blocker 1 - RESOLVED: root cause and fix
`brochure://` never committed because priority-10 GLib sources were starved.

- `WPEViewBB10` created a `GIdleSource` for frame delivery, attached it at
  priority `RunLoopDispatcher` (0) and returned `G_SOURCE_CONTINUE`.
- GLib's idle source `check()` always returns TRUE; `g_source_set_ready_time(-1)`
  does nothing for idle sources. The source was therefore permanently ready and
  dispatched every loop iteration, starving all lower-priority sources.
- WebKit's URI-scheme stream read runs on `g_input_stream_read_async` with
  `RunLoopSourcePriority::AsyncIONetwork` = 10 on WPE, so its callback never ran
  and the response never reached the web process.
- Fix (`engine/platform/bb10/WPEViewBB10.cpp`): the frame idle is now one-shot
  (`G_SOURCE_REMOVE`, ref cleared in the callback) and recreated on demand by
  `wpeViewBB10ScheduleFrame()`.
- Diagnostic proof (shell probe): with the old code, `idle prio=0` and
  `read prio=0` fired but `idle prio=10` / `read prio=10` never did; after the
  fix, priority-10 sources fire.

## Evidence (on-device, 2026-12-21)
- `brochure: load-changed 0` -> `decide-policy type=2` -> `load-changed 2` -> `load-changed 3`.
- `brochure://chrome/js/main.js:8:16: CONSOLE LOG brochure: bridge ready`
- eval: `{"bridge":"ready","inlineModule":"ok","classic":"yes","contentType":"text/html","href":"brochure://chrome/index.html","hasUrl":true,"readyState":"complete","webkit":true,"errors":[],"handlers":[]}`
- Bridge round trip JS -> native -> JS: ping sent, native replied,
  eval 2 s later: `{"reply":{"kind":"pong","payload":["roundtrip",42]}}`.
- `brochure: loadURL https://example.com/ -> OK` (URL field drove the engine client).
- Engine view after the load: `getUrl -> https://example.com/`,
  `getTitle -> Example Domain` - the page opened (Phase 1 exit criterion).
- Second bug fixed on the way: the scheme response must carry
  `Access-Control-Allow-Origin` (ES modules are CORS-mode even on the custom
  scheme); `webkit_uri_scheme_response_set_http_headers` is `(transfer full)`
  - unref'ing it after the call crashes in libsoup.

## Remaining Phase 1 work
- None: Phase 1 is complete and committed.

## Project layout (2026-12-21 restructure)
The app now lives in brochure-browser/ as a standard BB10 app project:
- brochure-browser.pro, config.pri, bar-descriptor.xml - project files
- assets/ - the chrome (index.html, styles/, js/) plus assets/images/ (stock PNGs)
- src/main.cpp - the native shell (was engine/app/native/main.cpp)
- translations/
engine/app/build.sh compiles brochure-browser/src/main.cpp and
engine/scripts/deploy-shell.sh pushes brochure-browser/assets as the
brochure://chrome root.  Verified on device after the move.

## Phase 2 progress (2026-12-21, in progress)
- Native tab manager in `app/native/main.cpp`: one engine view per tab,
  create/activate/close/load/back/forward/reload/stop, `reset` at startup to
  clear views left by a killed shell, JSON replies to the chrome.
- Chrome UI (`app/chrome/`): action bar (tabs, back, URL pill with clear,
  forward, go), title bar, tabbar panel (app menu + tab rows + add), new-tab
  page (shortcut grid, recent tabs), lazy `import()` screen stubs.
- Self-test proves on device: URL field -> tab+load; createTab -> second tab;
  tabbar row click switches the active tab and closes the panel; ping round
  trip still returns its payload.
- Deviation from the Phase 0 decision: the tabbar is currently part of the
  chrome view, not a separate WPE view. Reason: one view is far simpler to
  drive blind; split it when an animation actually needs independent windows.

---

## Direct-render track (wpe-bb10) - 2026-12-21

**Phase 5 (direct-render presentation): BLOCKED on display wake.**
Hypothesis: the panel is powered down, not that our window is black.
Evidence: `bb10-screenshot` returns an all-black frame while the group holder's
opaque gray window is mapped; `SCREEN_PROPERTY_POWER_MODE` reads ON
(0x7683) after `bb10-display-on on`; injected gestures no longer wake it.
Disproved hypothesis: stacking is not yet proven either way.

Working commands:
- Runtime deploy (USB phone from the build container):
  `docker exec bb10-wpe-dev sh /tmp/deploy-direct.sh`
- Engine start (GPU env): `docker exec bb10-wpe-dev sh /tmp/start-engine-usb.sh 8765`
- API forward from the Mac: `ssh -f -N -L 18776:127.0.0.1:8765 bb10webkit`
- Panel capture: `bb10-screenshot /accounts/1000/shared/camera/x.ppm`
- Gestures: `bb10-swipe x1 y1 x2 y2` (tap = zero length)
- Display power: `bb10-display-on on|off`

**Phase 7 (memory) continues headless.**

### Phase 7 (memory) results
- Page cache disabled vs enabled: WebProcess data 107M both (controlled re-measure).
  Not a memory win; stock default (on) kept, `BB10_PAGE_CACHE=0` opts out.
- ICU data trim 31.9M -> 16.5M: WebProcess crashed at startup. Reverted; do not retry.
- JSC heap cap 64M: WebProcess data 58M -> 59M (no win), page still loads.
  Not enabled (passthrough defaults empty).
- Conclusion: no further safe memory win found; stability prioritized.

### Phase 8 (repo/docs)
- wpe-bb10 repo synced and pushed at d7d70d9.

### Remaining
- Phase 5 direct-render presentation and phase 4 VKB/animations both need the
  bb10webkit display awake (see HUMAN.md). Panel captures are black while a
  gray holder window is mapped, so the display is asleep, not our window.

### Direct-render presentation (phase 5) - VERIFIED 2026-12-20
- Fixed: the first frame is always presented (`m_presentedOnce`); an empty
  initial damage set no longer suppresses the first swap
  (shim/fix-first-frame.py, AcceleratedSurface.cpp).
- Corner pattern loaded in a grouped view (debug app group bbdebugapp):
  TL red, TR green, BL blue, BR yellow - page visible, orientation correct.
  Earlier 180-degree observation no longer reproduces.
- Stacking: page window stays visible with the app window hidden
  (win visible 0) - it is an independent window above the app window, not
  a child that disappears with it.
- Touch coordinates: engine touch at (100,200) arrives in the page as
  exactly (100,200) - 1:1 mapping, no rotation offset.

### Platform integration (phase 4)
- Touch: proven (above).
- Key dispatch: method=key 'q' (0x71) typed into a focused input; the page
  shows value=q. Engine log: key view=1 down/up val=0x71.
- VKB channel: engine emits V 1 on input focus and V 0 on blur
  (`view 1 keyboard show` / `keyboard hide` in /tmp/bb10-engine.log);
  the app-side listener (libbb10input on 8767) is the app's part. The
  visible keyboard needs the focused app; a shell process calling
  virtualkeyboard_show() (tools/bb10-vkb.c) shows nothing. UDP 8767 is
  held by the other workstream's brochure-shell on this shared phone, so
  the visible-keyboard check belongs to the final app.
- Animations: CSS animation box moved between captures 1 s apart
  (x 346-465 -> 170-289) - continuous frame production and presentation.

### Note
- The engine was killed externally twice (shared phone) and the runtime lib
  was once truncated by an interrupted deploy; redeploy fixed it.

### Cleanup and requirements document (2026-12-20)
- engine/build: 3.7G -> 28M. Kept: bb10-engine, bb10-swipe/screenshot/key,
  wpe-loadcheck, WPEWebProcess-dfg, WPENetworkProcess-dfg, stock-* reference
  libs. Deleted: all PPM/PNG captures, core dumps, crash text dumps, old probe
  binaries and experiment data.
- Evidence kept: engine/docs/evidence/{direct-render-corners,touch-100-200,key-q}.png
- Phone ($D): removed test pages, debug logs, preload lib, bb10-vkb, direct
  dumps and 69 camera PPM captures; killed the debug app. Left the other
  track's files and the deployed tools.
- Document: engine/docs/ENGINE-REQUIREMENTS.md - full requirements list
  (device, build, runtime layout, env, GPU, Screen model, ports, app duties,
  verification, limits). Published in wpe-bb10 at 5e177ca.
## Project layout (2026-12-21, corrected)
brochure-browser/ is a standard BB10 app project at the workspace root:
- brochure-browser.pro, config.pri, bar-descriptor.xml - project files
- assets/ - chrome (index.html, styles/, js/) + assets/images/ (stock PNGs)
- src/main.cpp - native shell (was engine/app/native/main.cpp)
- translations/

Build wiring: /engine inside bb10-wpe-dev is ~/wpe-bb10/engine on the host,
so the app is mirrored to ~/wpe-bb10/engine/brochure-browser (container path
/engine/brochure-browser). engine/app/build.sh compiles
$ROOT/../brochure-browser/src/main.cpp and engine/scripts/deploy-shell.sh
pushes /engine/brochure-browser/assets as the brochure://chrome root.
Verified on device: 2 tabs, tab switch, History screen, find, security and
progress indicators all pass.

