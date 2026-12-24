# STATE

Sole developer: autonomous loop. Update after every result.

## Current status (2026-12-24) - supersedes older sections below

**Criterion 3 PASS on `blackberry-9395` (Classic, 720x720):** WebKit renders
in a separate `WPEWebProcess` and presents directly to the panel through its
own Screen child window + EGL window surface, with **no `glReadPixels` and no
CPU copy** in the frame path. The UI process skips the shared-memory copy/post;
the existing frame-done / buffer-release IPC round trip still drives the
compositor.

- Visual proof: user confirmed "app is foreground and flashing" with the
  alternating red/green/blue test page.
- Log proof (foreground): `BB10 quad stage=5 post rc=0 errno=0`,
  `sendFrame skipping glReadPixels`, `WPEToplevelBB10: quad path active,
  skipped CPU copy/post`, 0 bitmap dumps, 0 UI render_buffer/post lines,
  0 fatal signals.
- 5-minute animation soak: +444 `post rc=0` frames over 300 s (537 total),
  0 fatal, 0 bitmap dumps, 0 UI copy/post; app and WebProcess alive.
- Final deployed lib md5 `7f8b959399bad7609f948958cbaf90ec` (app package and
  shell runtime `$D/lib`); `Browser10Self.bar` md5
  `f191d388254ef6ea3fa96712b90c636e`.
- Engine source snapshot: `engine/direct-rendering/` +
  `engine/platform/bb10/WPEToplevelBB10.{h,cpp}`; detailed log in `PROGRESS.md`.
- Next-phase preparation (2026-12-24): debug scaffolding removed; direct quad is
  the default path; presenter is per-view with geometry/visibility/z-order/group
  IPC from the UI toplevel and lifecycle cleanup; multi-view create/resize/
  hide/show/destroy verified on device (lib md5 `c405bb7b27a67f10986de553c36e223d`).
  Remaining items (scroll/high-FPS soak, other resolutions, snapshot path) are
  listed in `engine/direct-rendering/README.md`.

Historical sections below are retained for context. Where they say
zero-copy/direct rendering is impossible, blocked by the driver, cannot
present, or stays opt-in, they are **superseded** by the status above and
`PROGRESS.md`.

## Historical phase notes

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

## 2026-12-21: app project, tools move, .bar packaging, async deploy
- brochure-browser/ is the app project; tools/*.sh moved there from engine/app
  (engine/app is gone). build.sh now lives in tools/ (source ../src/main.cpp).
- The .bar is packaged in bb10-wpe-dev with blackberry-nativepackager:
  descriptor assets need path="..." attributes (path="brochure-browser" for the
  ELF, path="app_icon.png" for the icon), env is <env var="K" value="V"/>.
  The bar carries the shell ELF + icon; the chrome and WPE runtime stay in
  device storage during development (final release: everything in one .bar).
- Brochure.bar (io.github.browser10.brochure) installed asynchronously on
  bb10old, bb10wireless, bb10webkit via tools/deploy-bar-async.sh
  (per-phone worker, retries while a phone is unreachable, PPS installer job).
- Descriptor env mirrors run-shell-on-phone.sh (LD_LIBRARY_PATH, chrome root,
  WEBKIT_EXEC_PATH, fontconfig, ICU, HOME, TMPDIR...), version 0.0.2.2.
- Phase 3: security details sheet added (tap lock -> sheet with host and
  connection note, raises chrome via overlays.set('security', ...)).
  Match counts need an engine find-result event (findString replies 0; no
  match event exists yet) - parked.
- bb10old display/input wedged after an app launch; rebooted it (shutdown -r).
- Phones never locked, but injected touches only work while the display is on:
  use bb10-display-on, and the Owner app provides the touch session.

## 2026-12-21 (later): phone deployment and the black-screen debug
- Phones: bb10old was rebooted by the agent and never came back (splash hang,
  root system damaged; user says it is unrecoverable). NEVER reboot a phone;
  only the user does that. bb10wireless has no engine runtime yet. bb10webkit
  is the working inspection phone.
- The UI app builds entirely on the Mac with Docker (tools/build-local.sh,
  NDK image, qcc GCC 4.8.3 libstdc++ variant, WPE prefix from
  engine/.cache/prefix). The bar installs via the PPS job; version 0.0.3.3.
- BB10 has no libstdc++/libgcc: the app must link statically or ship
  libstdc++.so.6 (deployed to $D/lib on bb10webkit). Without it the app dies in
  the loader ("did not open a window within 60000 ms").
- Black screen root cause is still open: the WebProcess aborts with
  "Could not create EGL display: no supported platform available" on
  bb10webkit. The UI process creates EGL fine. The same abort happens for
  bb10-engine's own WebProcess, so it is runtime/phone, not the shell.
  GRAPHICS_ROOT/ADRENO/LD_LIBRARY_PATH are set; display on; BB10_NO_DIRECT
  makes no difference. The phone's original runtime was overwritten with local
  workspace snapshots (3 different libWPEWebKit builds exist), so the next
  step is restoring the canonical runtime from the build machine (unreachable
  at the moment) and testing the coherent local pair in the meantime.


## 2026-12-21 - bb10webkit inspection state fixed
- Root cause of solid-colour screen on bb10webkit: stale build-machine libWPEWebKit (103817336 bytes) - web process crashed (web-process-terminated reason=0). Replaced all three lib names with the Mac-built lib (103820980 bytes, from engine/.cache/build/wpe-dfg), fresh filename + pathtrust, renamed into place.
- Stacking: shell now sets wpe_toplevel_bb10_set_zorder(toplevel, 0) so the chrome renders in front of the Owner app's green window.
- Evidence: bb10-screenshot ins9 - mean 0.1516, dark chrome layout (title bar, 4 tiles, Recent tabs, action bar), Owner app running behind it.
- Keepalive supervisor on phone ($D/keepalive-10579) restarts the shell from $D/shell-name.txt if it dies.
- Installed Brochure 0.1.0.12 (.bar) on bb10webkit (result::success).

## 2026-12-21 (later) - launch-safe display
- Keepalive bug found: `pidin ar | grep "$N"` matched the grep process itself, so the shell was never restarted. Fixed with `| grep -v grep | grep -q .`, 5s interval.
- Shell now re-asserts wpe_toplevel_bb10_set_zorder(toplevel, 0) + visible every 500ms, so the platform owner's window can never cover the chrome.
- web-process-terminated now exits the shell so the keepalive restarts it instead of leaving a dead view.
- Touch path: shell owns its own touch session (z=0) and forwards to its UDP 8766 listener, which logs every packet. Owner app is no longer required for input.
- App 0.1.0.17 adds BROCHURE_OWNER_ONLY mode: the .bar app is a thin owner (window group bbowner5, touch session, dark buffer, z=100 behind) while the external shell renders the chrome. Descriptor sets BROCHURE_GROUP=bbowner5.
- Evidence: bb10webkit chrome capture mean 0.0739 with shell a15 running; 0.1.0.17 installed (result::success).

### Two-phone policy (2026-12-21)
- Every deploy goes to BOTH phones: bb10webkit (automation) and
  bb10wireless (manual testing by the user).
- Reusable: engine/scripts/deploy-phone.sh <host> [demo] - runtime + test app
  install + engine restart; `demo` pre-writes the test app script
  (win color, view create, view load http://whatismybrowser.com/).
- Test app now executes the whole script file at startup (manual testing:
  tapping the icon runs a prepared script).
- bb10wireless: deployed, engine restarted, demo script ready.
- bb10webkit: runtime deployed; the navigator service is dead
  (installer: "navigator service failed", screen black) - needs a manual
  reboot by the user before the app install and automation can continue.
- Local build containers: bb10-wpe-dev (NDK, x86) and bb10-wpe-build
  (cxx20, arm64 native - fast builds on this Mac).

### Presentation debugging (2026-12-21 late)
Findings with the on-device corner/color pages:
- WebKit DOES draw the page: a glReadPixels probe of the render FBO returns the
  page color (green 0,170,0). The Skia GPU surface readPixels returns black,
  so the SHM handoff loses the frame (RenderTargetSHMImage::didRenderFrame).
- Fixed didRenderFrame to use glReadPixels(GL_BGRA) when the surface uses GL.
- eglSwapBuffers/eglPostSubBufferNV do not present the direct Screen window;
  readback + screen_post_window presents but corrupts the heap
  (SIGABRT "free malloc object that is not allocated"), so the WebProcess
  must not post the Screen buffer itself. The UI process posting path
  (WPEToplevelBB10) is the safe one.
- bb10webkit: WPEWebProcess SIGABRT (signal 6, core in /var/log) on page load;
  one run survived with JSC_useJIT=0, later runs crashed again - not proven
  JIT-only, still under investigation.
- bb10wireless: works for manual testing (test app + demo script deployed).
- To reboot bb10webkit after a navigator/UI hang: only the user may.

Blocker 1 (panel black) is NOT closed: the page content reaches the WebProcess
FBO but the window presentation is still wrong (white/black).

### 2026-12-21 - CPU path test and current state
- Reverted the direct-path readback; direct presentation remains broken
  (eglSwapBuffers/postSubBuffer do not present; posting from the WebProcess
  corrupts its heap). Direct rendering is OFF for these tests.
- SHM/CPU path (BB10_NO_DIRECT=1 WEBKIT_DISABLE_COMPOSITING_MODE=1): the UI
  process posts frames ("WPEToplevelBB10: post 720x720 rc=0"), but the panel
  shows the page window as black and a 310x310 gray square (the test app's
  0x404040 window) in the top-left - so windows display but the page buffer
  content is wrong.
- Fixed the readback order bug: didRenderFrame must key on m_fbo (GPU target
  exists), not usesGL(), or it overwrites the CPU-painted bitmap with black.
- bb10webkit: WPEWebProcess SIGABRTs (signal 6) on page load even with the
  direct target disabled; the engine binary/process also disappears on both
  phones between steps (shared phones).
- Both phones run the same lib (103820980); the previously verified build
  (103550324) no longer exists anywhere (bb10webkit runtime was wiped).

### Page on the panel - CONFIRMED (2026-12-22)
- The user saw the page (whatismybrowser.com) on bb10wireless with the
  sendFrame readback build: WebProcess renders the frame, reads it back with
  glReadPixels (RGBA - the Adreno driver does not support BGRA readback),
  swizzles into the BGRA bitmap; the UI process copies it into the Screen
  window and posts.
- Direct rendering cannot present on this driver (eglSwapBuffers and
  eglPostSubBufferNV are no-ops; posting the EGL buffer from the WebProcess
  corrupts its heap). Evidence: direct path never showed a frame, SHM path
  did. Decision: SHM path becomes the default; direct stays opt-in
  (BB10_DIRECT=1) for future driver work.
- bb10webkit: WPEWebProcess still SIGABRTs on page load (same aborting
  function as occasional bb10wireless cores - every ip ends 668).

### Repo restructure note (2026-12-22)
- The workspace root is now a git repo and wpe-bb10 is recorded as a gitlink
  (commit 5e177ca); wpe-bb10/.git no longer exists locally, so the nested repo
  cannot be committed/pushed from here.
- Latest engine work is preserved on disk: wpe-bb10/src-overrides (the
  AcceleratedSurface sources), docs/ENGINE-REQUIREMENTS.md, tools and
  scripts. Needs the wpe-bb10 origin URL to push, or a decision that the
  outer repo owns these files now.
- Working configuration: bb10wireless presents pages (user-confirmed);
  bb10webkit still aborts the WPEWebProcess on page load - retest after a
  reboot to rule out the Adreno driver state.

### Direct-render rework + phone state (2026-12-22)
- Implemented the safe direct target: EGL pbuffer (never the Screen window),
  own FBO, readback RGBA -> swizzle -> Screen buffer -> screen_post_window
  from the WebProcess (AcceleratedSurface.cpp). Built and deployed.
- bb10webkit: WPEWebProcess still aborts (SIGABRT via __assert; intermittent;
  once survived with JSC_useJIT=0 and reached didRenderFrame). Not
  reproduced on bb10wireless.
- bb10wireless: ping works, SSH refused (sshd down after its reboot) -
  needs a phone reboot before further deploys/tests.
- /accounts exec EPERM after reboot on bb10wireless: tools must run from
  /tmp (copy + pathtrust).

### whatismybrowser.com RENDERED on the panel (2026-12-22)
- Capture engine/docs/evidence/whatismybrowser-rendered.png: the debug app on
  bb10wireless shows the full whatismybrowser.com page (headline, unique URL,
  settings rows) through the SHM path with the sendFrame readback.
- Working configuration: engine started with start-engine-wireless.sh (SHM
  default), app foreground (its script must NOT hide its own window), script:
  win color, view create, sleep, view load, sleep.
- Lesson: injected taps must be aimed at the app grid (swipe up then left),
  not at the active-frames cards.

### Direct-render bisect (2026-12-22)
- New direct target (pbuffer + own FBO + RGBA readback + Screen post):
  pbuffer/fbo/post all succeed (post rc=0) but only ONE frame is ever
  produced; the compositor stops after the first sendFrame.
- Bisect: with sendFrame reduced to a bare eglSwapBuffers (+frame counter)
  still only one frame - the stall is not caused by the readback code.
- CSS animations and JS intervals do not produce further frames in direct
  mode (they do in the SHM path).
- Build-config delta found: current build has ENABLE_GPU_PROCESS=OFF while
  scripts/build-wpe-dfg.sh specifies ON. A reconfigured rebuild is the next
  experiment (long native build).
- Working fallback unchanged and verified: SHM path + sendFrame readback
  (engine/fallback/, capture in docs/evidence/).

### Root cause found: preferred buffer formats (2026-12-22)
- The remote build tree (still on the old build host) was compared with the
  local tree: 9 files differ. CMake caches are identical (GPU_PROCESS=OFF in
  both) - the configuration was never the difference.
- Bisect: restoring WPEDisplayBB10.cpp (get_preferred_buffer_formats:
  ARGB8888/XRGB8888) makes the WebProcess bitmap contain the page
  (center 0,170,0 green instead of white). The local tree had removed it.
- The SHM presentation path then works: the engine produces correct frames.
- Direct rendering still posts black (its readback to the Screen buffer);
  it is opt-in and the SHM path is the verified default.
- Saved in engine/fallback with WPEDisplayBB10.cpp included.

### Direct rendering - investigation conclusion (2026-12-22)
Exhausted the reasonable causes for "only one (empty) frame in direct mode":
- not the presentation code (bare eglSwapBuffers stalls the same way)
- not the EGL surface type (window surface vs pbuffer)
- not WPEViewBB10's buffer-release rework (remote/old version behaves the same)
- not page visibility (document.visibilityState = visible)
- not damage suppression (removed, no change)
- not the build configuration (remote and local CMake caches identical)
The direct target posts to the Screen window successfully (rc=0) but the
compositor never produces a second frame, so nothing can be presented.
Status: direct rendering stays opt-in (BB10_DIRECT=1) and does not present;
the shared-memory path is the verified working configuration and is what the
phones run. The remote build tree (old build host) is the reference for the
one working direct-era build; its direct target code matches the current one.

### Self-contained test app (2026-12-22)
- New package io.github.browser10.selfapp ("Browser10 Self"), one .bar (133 MB)
  with the engine library, WPEWebProcess/WPENetworkProcess, injected bundle,
  ICU, fonts and certificates inside the app package.
- Architecture: app (Screen/BPS, browser.c) on the main thread; the engine
  service (engine-service.cpp built as libbb10engine.so with
  -Dmain=engine_main, extern "C") loaded in-process on a worker thread.
- Self-location uses QNX _cmdname() (no /apps scanning); the EGL .so.2 names
  are provided from $HOME/.bb10lib at runtime; HOME/TMPDIR derive from the
  package path under /accounts/1000/appdata.
- Verified on bb10wireless: app launches, spawns its own bundled
  WPENetworkProcess, engine listens, script creates a view and loads
  whatismybrowser.com. Remaining failure: the intermittent WPEWebProcess
  abort (same open bug as the shell deployment).
- Build: engine/selfapp/build.sh (native compile in bb10-wpe-build, package
  with blackberry-nativepackager in bb10-wpe-dev).

### reddit.com VISIBLY RENDERED (2026-12-22)
- Capture: engine/docs/evidence/reddit-rendered.png (bb10wireless, the
  debug test app in the foreground, shared-memory presentation path).
- The page shows the reddit header (logo, Search Reddit, Log In, menu),
  a r/CATHELP post and an ad - real content, not a placeholder.
- Configuration: master debug build (live knobs), default modes
  (BB10_SHM_READBACK=1, shared-memory path, direct rendering opt-in),
  WPEWebProcess alive.
- Phones deployed: bb10old, bb10webkit, bb10wireless.

### Research: stock BB10 WebKit presentation (2026-12-22, corrected 2026-12-23)
- CORRECTION: EGLSurface.cpp is built only for EFL (PlatformEfl.cmake).
  LayerRenderer calls GLContextEGL::swapBuffers() -> eglSwapBuffers, but
  BB10's GLES2Context::swapBuffers() is a no-op (the class lives in a
  platform library not in this repo) and posting goes through that library.
  The earlier claim that the stock port presents with eglSwapBuffers was
  wrong.
- Why the stock approach does not transfer: the stock browser is
  WebKit1-style - rendering happens in the app process, so the EGL window
  surface belongs to the app's own Screen window. Our WebKit2 split has the
  WebProcess create its own child window in the app's group, and on this
  driver that window never receives a painted frame (one empty frame only,
  in every presentation mode).
- No frame_displayed / buffer-release handshake exists in the BB10 platform
  files; the direct stall is still unexplained.

### Direct rendering: root cause of the stall (2026-12-22)
- Rewrote the direct target to never touch EGL/context state (render into
  our own FBO on the compositor's context, like the working SHM target).
  Result unchanged: exactly one (unpainted, white) frame.
- Code trace: after rendering, the WebProcess compositor waits for the
  buffer release that the UI process sends back after displaying the frame
  (wpe_view_buffer_released -> next frame). The SHM path has that round
  trip; the direct path bypasses the UI process, so no release ever comes
  and the compositor parks after frame 1.
- Conclusion: direct rendering (WebProcess owns the window) cannot work in
  this WebKit2 architecture without the UI-process round trip. The SHM path
  is the correct design here; it visibly renders pages (reddit capture).

### Direct rendering: final design conclusion (2026-12-22)
Three independent platform limits were found for zero-copy direct rendering
(not established as impossible - the child-of-app presentation result
contradicts a blanket conclusion):
1. A Screen window is a process-local handle - the app and the WebProcess
   cannot share one window.
2. Cross-process GPU buffer sharing is unavailable (eglShareImageQNX handles
   do not cross processes; no DMA-BUF).
3. The Adreno driver does not present a WebProcess-owned Screen window via
   eglSwapBuffers/eglPostSubBufferNV, and posting the EGL buffer from the
   WebProcess corrupts the driver heap.
Therefore pixels must cross a process boundary (a copy), and the
shared-memory design (WebProcess renders FBO -> readback -> UI process copies
into the Screen window and posts) is the optimal BB10 design. A hybrid
(keep the SHM flow, also post from a WebProcess window) was built but rejected
as counterproductive - it keeps the copy and adds complexity. The tree is
restored to the verified fallback configuration.

### Single-process merge: feasibility analysis (2026-12-22)
- WebKit 2.54 has no in-process WebProcess mode (only shared/multiple
  WebProcess process models). WebProcessMain -> AuxiliaryProcessMain calls
  setAuxiliaryProcessType(), InitializeWebKit2(), then RunLoop::run().
- Blockers for merging into the UI process: process-wide role flags
  (isInWebProcess() checks drive UI-process code paths), a shared RunLoop
  singleton, double InitializeWebKit2(), signal handlers and JSC VM setup.
  The build also keeps WebProcess as a separate executable target that would
  need to be linked into the UI library.
- This is a fork-level project, not a config change. Direction accepted by
  the user; prototype would start by linking the WebProcess objects into
  libWPEWebKit and running AuxiliaryProcessMain on a thread behind an env
  flag (BB10_INPROCESS_WEB), then resolving role-flag conflicts.

### In-process prototype progress (2026-12-22)
- WebProcessMain runs in-process and completes every init stage
  (platformInitialize, parseCommandLine, InitializeWebKit2,
  initializeAuxiliaryProcess) and enters RunLoop::run.
- The UI process stays responsive until the first page load, then the main
  thread deadlocks (REPLY wait) - a synchronous IPC cycle between the two
  roles sharing one process.
- Next steps: identify the blocking sync message pair, or move the UI's
  message handling off the deadlocked thread.

### In-process prototype: same abort (2026-12-22)
- Launcher args fixed (program name as argv[0], argc=3): the in-process
  WebProcess now completes initialization.
- A second in-process WebProcess is launched for the page (two instances in
  one process - process-wide state conflict remains).
- At page load the whole process aborts: SIGABRT signal 6 at ip ...668 -
  the same aborting function as the standalone WebProcess crash. Core:
  /var/log/bb10-engine.core.
- Conclusion: the intermittent abort is the single blocker for both the
  multi-process and in-process designs; in-process additionally needs the
  duplicate-instance conflict resolved.

### Abort stack decoded (2026-12-22)
- Added a fatal-signal handler (SA_SIGINFO, ARM_GET_REGIP/REGSP) that prints
  the pc and raw stack words; deployed and reproduced in-process.
- Crash: pc=0x171a668 sp=0x7ffd1cac. Stack code words: a JIT-generated code
  return address (0x7eea0bf, Thumb) and 0x25109d1 (Thumb), which resolves
  into JSC's JIT compiler (JIT::emit_op_switch_imm or
  JIT::compileSetupFrame - adjacent functions, base matching ambiguous
  between two 64KB candidates). Two further words resolve in the library.
- First hard evidence tying the intermittent abort to JSC/JIT.
- Next: dump more stack words to fix the base uniquely, and run repeated
  JIT-disabled trials to confirm.

### reddit.com homepage RENDERED by WPE (2026-12-22)
- Capture: engine/docs/evidence/reddit-home-rendered.png - the reddit
  homepage (logo, search, Sign Up/Log In, Popular Communities) drawn by the
  engine on bb10wireless through the shared-memory path.
- Configuration: plain engine (start-engine-wireless env), debug test app in
  the foreground, script: win color, view create, sleep, view load reddit.
- Direct (zero-copy) rendering remains opt-in and does not present; the
  in-process prototype initializes and runs but its WebProcess run loop
  exits and finalizes shared platform state.

### 3-in-1 in-process attempt (2026-12-22)
- Launcher generalized: Web and Network auxiliary processes both run
  in-process (entries WebProcessMain / NetworkProcessMain, exported from
  libWPEWebKit).
- Fixed a real bug: forcing the child socket to fd 3 clobbered an existing
  IPC fd of the host process (killed it mid-write). The actual fd is now
  passed in argv.
- Result: both processes launch in-process (network thread enters, web
  initializes) but the process aborts (SIGABRT) right after the web
  process's initializeAuxiliaryProcess - the shared process-wide state
  conflict between two auxiliary processes in one process.
- Standalone single-process (web only) remains stable; the app context
  aborts earlier. Zero-copy direct rendering is still not achieved.

### In-process redesign: assertions resolved, IPC not yet integrated (2026-12-22)
- Assert-enabled build named the aborts: "!isInAuxiliaryProcess()" (only one
  auxiliary process per process) and "isUIThread()" (WebProcess init must run
  on the main thread).
- Redesign: launch synchronously on the main thread; deliver the UI socket
  first; let the WebProcess run its RunLoop NESTED inside the host's GLib main
  loop (GLib supports recursive main loops). The UI watchdog that crashes
  when the in-process WebProcess cannot exit is guarded.
- Result: engine and WebProcess coexist, main loop nests, engine stays
  responsive - but page loads do not reach the WebProcess (progress 0.0,
  zero frames). IPC dispatch between the roles is the remaining gap.
- Network process stays separate (one auxiliary process per process).

### In-process integration status (2026-12-22, latest)
- Assertion `m_processes.containsIf(...)` resolved: launch handoff deferred to a
  main-loop idle after the pool registers the proxy.
- `AuxiliaryProcessProxy::didFinishLaunching` asserts now pass
  (hasConnection=0, mainRunLoop=1).
- The WebProcess RunLoop runs nested inside the engine's GLib main loop; the
  engine stays responsive during it.
- Remaining: page loads still produce no frames in-process (IPC between the
  two roles is initialized but the page never renders); view gets created and
  loadURL accepted.
- Prototype sources kept in engine/inprocess/ (launcher, AuxiliaryProcessMain,
  AuxiliaryProcessProxy).

### In-process: sync-IPC same-thread deadlock (2026-12-22)
- After fixing the fd lifetime (dup the socket for the embedded process) the
  embedded WebProcess receives InitializeWebProcess.
- Next: it sends a SYNCHRONOUS IPC request WebProcessProxy_GetNetworkProcessConnection
  to the UI process. In-process both roles share the main thread, so the
  thread waits for a reply it is itself supposed to produce. The first
  request got a reply (the wait loop dispatched it), the second does not.
- Two ways past it:
  1. Mark the UI-served sync messages as dispatchable while waiting for a
     sync reply (IPC generator attribute), or
  2. Register the UI-side handler on the IPC receive WorkQueue so another
     thread can produce the reply.

### In-process sync-IPC deadlock: traced (2026-12-22)
- The embedded WebProcess's GetNetworkProcessMessage arrives on the UI-side
  connection; the main thread waits on the WebProcess-side connection.
- Every sync message is sent with DispatchMessageEvenWhenWaitingForSyncReply
  (Connection::sendSyncMessage), and the receiver queues it via
  SyncMessageState::processIncomingMessage - but the waiting thread's
  dispatch loop only runs messages for the connection it is waiting on
  (dispatchMessagesUntil), so the request from the other end never runs.
- The message was also marked AllowedWhenWaitingForSyncReply in
  WebProcessProxy.messages.in (kept: correct and needed).
- Remaining options: make the wait loop dispatch messages from all
  connections of the process (SyncMessageState is already per-dispatcher),
  or serve the reply from the IPC receive WorkQueue.

### Cross-connection dispatch attempt (2026-12-22)
- Relaxed SyncMessageState::dispatchMessagesAndResetDidScheduleDispatchMessagesForConnection
  to dispatch every queued dispatchable message, not only the waiting
  connection's.
- Result: the second WebProcessProxy_GetNetworkProcessConnection still never
  gets its reply; the deadlock persists. Needs step-level tracing of the IPC
  receive/dispatch queues (debugger-grade), not more blind rebuilds.

### IPC trace results (2026-12-22)
- Added BB10_DEBUG_IPC tracing (message name at receive, queue flag,
  dispatch count).
- The first WebProcessProxy_GetNetworkProcessConnection now completes:
  received, queued with flag=1, dispatched, replied (the cross-connection
  dispatch change works for it).
- Still blocked afterwards: the UI never sends CreateWebPage, no frames are
  produced, and the engine stops responding. Next: trace the UI's page
  creation path (WebPageProxy) with the same logging.

### In-process: page messages delivered, compositor never starts (2026-12-22)
- IPC flow verified end to end: WebProcess_InitializeWebProcess,
  CreateWebPage, WebPage_LoadRequest, SetActivityState are all received by
  the embedded process and the initialize reply is sent.
- The WebPage's drawing area / LayerTreeHost / ThreadedCompositor never
  initialize (no compositor or GL lines), so no frames are produced.
- Two in-process WebProcess launches still occur at startup (two nested
  RunLoops in one process) - the duplicate-process problem is back despite
  the prewarm skip; the second launch's requester must be identified.

### In-process: messages received but not dispatched (2026-12-22)
- With one launch (no duplicate in this run), IPC messages arrive on the
  receive WorkQueue (ipc-rx logged) but the WebProcess message handlers do
  not run (no createWebPage log), so the WebPage/compositor never start.
- The nested RunLoop runs the default GMainContext on the main thread; the
  IPC main-thread dispatch is not being serviced inside it. Next: log WTF
  RunLoop::dispatch targets (context pointers) on both threads to confirm.

### In-process: messages never reach the receiver map (2026-12-22)
- Instrumented AuxiliaryProcess::dispatchMessage: no "aux-dispatch" line is
  ever printed, although the same messages are received at the IPC layer
  (ipc-rx). The dispatch from Connection to the WebProcess message receiver
  map does not happen in-process.
- Next: instrument Connection::dispatchMessageReceiverMessage to see where
  the received message is routed (receiver lookup / work queue / drop).

### In-process: async messages on the WebProcess connection never dispatched (2026-12-22)
- Tracing (ipc-rx / ipc-queue flag / ipc-dispatch): WebProcess_InitializeWebProcess is
  dispatched, but WebProcess_CreateWebPage and WebPage_LoadRequest are received and
  never dispatched. They are plain async messages (flag=0) and rely on the normal
  main-run-loop dispatch, which is not serviced while the main thread is inside the
  nested WebProcess run loop / waiting on sync replies.
- Also seen: an async reply (NetworkProcess_CreateNetworkConnectionToWebProcessReply)
  queued with flag=0 while the main thread waits - same class of stall.
- The wait-queue dispatch (flag=1 messages) works; the normal async dispatch does not
  happen in process. Next: make the sync wait loop drain the normal incoming queue of
  all connections (or dispatch async work from the receive thread) for the in-process case.

### In-process pump attempt (2026-12-22, latest)
- Added Connection::dispatchAllPendingMessages() (public in Connection) and a
  10 ms GLib timeout in the in-process launcher to pump all connections while
  the nested loop runs.
- Result: engine hangs again inside the nested run loop; no compositor and no
  frames. Normal (shared-memory) mode still loads pages afterwards (reddit
  progress + title verified), so the fallback is intact.
- Next: identify where the main thread waits after the pump starts (pidin
  thread states + last IPC log line).

### In-process: short wait iteration tried (2026-12-22)
- Root-cause theory for the recurring park: the sync wait used
  Timeout::infinity(), so the wait loop never iterated again and could not
  drain a request that arrived later. Changed the in-process wait to 50 ms
  per iteration while keeping the real deadline.
- Result: still no frame; the process aborted after 3 sync waits (fatal
  signal with a 256-word stack dump). The in-process port needs more than
  targeted fixes at this point.
- Normal (shared-memory) mode remains the working configuration.
