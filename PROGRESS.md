# PROGRESS

## Goal
Port WPE WebKit 2.54 to BB10 (QNX) with direct GPU rendering, verified on device:
1. builds and starts on device
2. a real web page visible
3. GPU accelerated, no software rasterizer, no CPU readback/copy of frames
4. scrolling/animation for 5 minutes without a crash

## Current milestone
Criterion 3 - zero-copy presentation.

## What works
- WPE 2.54.4 builds for BB10 (bb10-wpe-build container, native arm64 on this Mac)
  and the engine starts on the phone.
- Real pages are visible on the Classic panel via the shared-memory path
  (reddit.com and whatismybrowser.com, captures in
  engine/docs/evidence/).
- JIT + DFG enabled; Skia GPU compositing works (GL context, GrDirectContext
  created; the render FBO contains the page pixels - verified by probe).
- The engine renders into an FBO; the UI process copies the readback into a
  Screen window and posts it.

## What fails and why
- Direct target (WebProcess owns the Screen window): only one (unpainted)
  frame is produced in my tests, in every presentation mode tried (swap,
  post-sub-buffer, readback+post). Cause not yet proven.
- eglSwapBuffers/eglPostSubBufferNV do not present a WebProcess-owned Screen
  window on the Adreno driver; posting the EGL-owned buffer corrupts the
  driver heap.
- Cross-process buffer sharing is unavailable (eglShareImageQNX handles do
  not cross processes; no DMA-BUF).
- In-process WebProcess: launches and initializes on the main thread with a
  nested run loop, but aborts under sustained operation.

## Build / deploy commands
- Build (native, fast): `docker exec bb10-wpe-build sh -c 'cd /cache/build/wpe-dfg && ninja -j4 WebKit WebProcess'`
- Deploy one lib: `cat <lib> | ssh <phone> 'cat > /accounts/1000/shared/misc/bb10-wpe/lib/libWPEWebKit-2.0.so.1.deploy'` then `mv` to `.so.1.11.7` + pathtrust (the other names are symlinks).
- Start engine: ssh to the phone, run `/tmp/bb10-engine` with the full env (see engine/fallback/start-engine.sh).
- Assert-enabled diagnostics: `/cache/build/wpe-assert`.

## Latest results (2026-12-23)
- EGL probe on device: extensions include EGL_KHR_image_pixmap, EGL_KHR_image,
  EGL_KHR_gl_renderbuffer_image, EGL_NV_post_sub_buffer, EGL_QNX_shared_image;
  GL_RENDERER=Adreno (TM) 225.
- Tried EGLImage from the Screen window buffer as the FBO color buffer:
  eglCreateImageKHR returns no image with no EGL error - the pixmap path is
  not functional on this driver.
- Isolated minimal test (tools/bb10-egltest.c, variants):
  - EGL window surface needs Screen buffers first (else EGL_BAD_ALLOC).
  - eglSwapBuffers succeeds but the panel does not update.
  - Posting the window buffer after swap does not help.
  - An initial screen_post_window before EGL makes eglCreateWindowSurface
    fail (EGL_BAD_ALLOC) in that test.
- Open question, not a conclusion: why eglSwapBuffers alone does not update
  the panel in my control.

## Controls (2026-12-23, home-screen apps, one change per test)
- Step 1 control (engine/controlapp, launched from home screen):
  - eglSwapBuffers only: swap alone did not present in my control; cause
    unknown (720+ swaps logged, panel stayed on the first frame).
  - plus screen_post_window after each swap: panel cycles red -> blue ->
    green.
- Step 2 control (child process spawned by the app, 360x360 child window
  joined to the app group, z=5, insensitive, visible; parent foreground):
  - child-center pixels red -> blue across captures: PASS. A child process
    of the app presents into the app's window group.
  - The parent's own window did not show (outside pixel = home screen);
    the child window is what presents.
- Observation: the child window of the app's process tree presented;
  windows created by a root-shell process did not. Root-shell launches are
  therefore not valid visibility tests.

## Step 3 - Dec-20 reference vs current tree (differences that could matter)
The wpe-bb10 git objects are not on this Mac (the workspace repo only has a
gitlink). The Dec-20 source of the engine files was recovered earlier from
the old build host; the differing engine files are:
1. AcceleratedSurface.cpp/.h - presentation path (Dec-20: EGL window surface
   + simple swap/post-sub-buffer; current: experimental direct/hybrid targets
   and readback modes). MATTERS.
2. WPEPlatform/wpe/bb10/WPEViewBB10.cpp - buffer release logic (Dec-20:
   persistent idle source; current: per-frame source). MATTERS for frame flow.
3. WPEPlatform/wpe/bb10/WPEToplevelBB10.cpp - window adoption feature and
   probes added since. MAY matter (window creation/posting).
4. WPEDisplayBB10.cpp - preferred buffer formats; already restored to the
   Dec-20 version. Matters (fixed the blank page).
5. Platform/IPC/Connection.cpp - in-process dispatch changes made this
   session; the cross-connection dispatch change is NOT gated by an env var.
   MATTERS - must be re-checked or reverted for the multi-process baseline.
6. In-process-only patches (ProcessLauncherGLib, AuxiliaryProcessMain,
   WebProcess watchdog, WebProcessPool prewarm) - gated by BB10_INPROCESS_WEB
   except the watchdog guard; inert in normal mode.
4 URL-scheme files differ but belong to the brochure:// work, not presentation.

## Step 4 - attempted (2026-12-23)
- Implemented in AcceleratedSurface.cpp behind BB10_PRESENT_QUAD: the
  shared-memory FBO gets a texture color attachment; a child Screen window
  is created in the group; the FBO texture is blitted to framebuffer 0 with
  a full-screen quad, then eglSwapBuffers + screen_post_window. The normal
  IPC frame flow is kept for compositor control.
- Result: the self-contained app loads the page but the WPEWebProcess
  aborts (SIGABRT) before a frame reaches the quad presenter, so it is not
  yet exercised. Blocked by the crash below.

## CRASH - WPEWebProcess SIGABRT (open)
- Same aborting code path in every run (low bits of the offset constant).
- Cores are truncated QNX dumps: ntoarm-gdb cannot load the library table
  even with a device-path sysroot (tried), so no symbolized backtrace yet.
- Assert-enabled build available (/cache/build/wpe-assert); deploying it to
  run the normal multi-process engine and capture the assertion message.

## Next action
Read the assertion message from the assert-enabled run, fix the crash, then
re-run step 4 (quad presentation) and verify the panel.

## Step 3 - abort counts (2026-12-23, clean baseline, bb10wireless)
Same clean binary (lib md5 f262c5179fe197b9cd1a27d37b148e19,
WPEWebProcess md5 bc943213c83f52a925e9a22a966e2523), 10 page loads each:
- BB10_PRESENT_QUAD off: 0 aborts / 10 launches.
- BB10_PRESENT_QUAD on: 10 aborts / 10 launches (SIGSEGV, same pc suffix,
  after "quad: drew / swapped / posted / restored" in the surviving runs).
The quad presenter itself is the deterministic crash source, so it can be
debugged directly (bisect its stages); the intermittent abort without quad
did not reproduce in 10 launches.

## Step 0 baseline (2026-12-23, criterion-3 plan)
- Cross-connection dispatch change: NOT in the tree (clean baseline
  restored earlier; verified by grep).
- Quad path off, 10 loads of reddit.com via engine BB10_START_URL,
  shell-launched engine on bb10wireless: aborts 0 0 0 0 0 0 0 0 0 0.
  Lib md5 24596bf18ad64a5b21126e82929a9381; WPEWebProcess md5
  bc943213c83f52a925e9a22a966e2523.
- Stage bisect build: BB10_QUAD_STAGE (1 create window/buffers/EGL surface,
  2 makeCurrent + restore, 3 draw quad, 4 swap, 5 post), lib md5
  3ed27e506dd34d863e9e382142ef2fe2, 10 reddit loads per stage.

## Step 1 bisect result (2026-12-23)
10 reddit loads per stage, lib md5 3ed27e506dd34d863e9e382142ef2fe2:
- stage 1 (window/buffers/EGL surface): 0 aborts
- stage 2 (makeCurrent + restore):        0 aborts
- stage 3 (draw quad):                    0 aborts
- stage 4 (eglSwapBuffers):               0 aborts
- stage 5 (screen_post_window):           0 aborts
No crashing stage: the earlier 10/10 SIGSEGV does not reproduce on the clean
baseline. Step 3 (prove presentation) needs the app launched on the phone;
injected taps are not landing, so this is waiting on the user touching the
phone once.

## App-launched engine abort root message (2026-12-23, blackberry-9395)
- Binary under test in app: lib md5 300c9e8e7744fc1ca18735a0468744e4 (quad off,
  BB10_PRESENT_QUAD=0 via /tmp/bb10-debug-BB10_PRESENT_QUAD, stage unset).
- App UI process stderr (appdata/<pkg>/logs/log) contains the real message:
  `** (process:...): ERROR **: Unable to spawn a new child process: Bad file
  descriptor` followed by fatal signal 5 (g_error -> abort -> raise).
  Source: ProcessLauncherGLib.cpp QNX fork() branch, `if (pid < 0)
  g_error("Unable to spawn a new child process: %s", g_strerror(errno));`.
- Shell-launched engine with the SAME lib md5 3c5a751f... (stderr-split build)
  spawns WPENetworkProcess and WPEWebProcess, loads https://example.com/,
  getTitle = "Example Domain", keeps rendering; 0 fatal.
- Therefore the app failure is at WebProcess spawn (fork returning -1/EBADF),
  before WebProcess main() runs (no web-stderr.txt created for WebProcess;
  NetworkProcess was spawned earlier at app startup fine).
- Not yet established why fork() fails in app and not in shell: adding fd table
  and fork errno logging in ProcessLauncherGLib QNX branch next.

## WebProcess abort root cause: ICU_DATA layout (2026-12-23, blackberry-9395)
- App WebProcess aborted in JSC::VM::create -> initializeAvailableTimeZones ->
  intlAvailableTimeZoneEntries (ICU timezone enumeration), pc raise/SIGABRT,
  right after GLDisplay init.
- One-variable test on shell engine (no rebuild): same lib, only
  ICU_DATA=/apps/.../native/share/icu (which contains 76.1/icudt76l.dat)
  instead of $D/share/icu (icudt76l.dat directly) -> WebProcess aborts the
  same way, title empty. So the abort is caused by the app's ICU data layout.
- Fix: stage icudt76l.dat directly into native/share/icu (same as push-wpe.sh)
  instead of a 76.1/ subdirectory; selfapp/build.sh updated.
- Note: one earlier app load also hit fork() EBADF in ProcessLauncherGLib.cpp
  (g_error "Unable to spawn a new child process: Bad file descriptor"); a
  later fresh app launch forked fine (clientFD=22 serverFD=23, rc>0). Kept the
  fd/fork diagnostics; treat as separate intermittent issue if it recurs.

## App 10-launch baseline, quad OFF (2026-12-23, blackberry-9395)
Package built after ICU_DATA fix; lib md5 f258cfb7 (later 300c... split build
with toggle fix). Toggle /tmp/bb10-debug-BB10_PRESENT_QUAD=0 (newline now
stripped; verified WebProcess env BB10_PRESENT_QUAD=0, 0 quad log lines).
10 app launches via launcher PPS msg::start, script does view create +
view html round.html + destroy:
  fatal=0 quadlines=0 load=1 renders=1..2 spawnerr=0 for all 10 runs.
=> app-launched WebProcess stable with quad off.

## Next: stage bisect in app context
Align BB10_QUAD_STAGE: 1=create child window/buffers/EGL surface only;
2=+makeCurrent then restore previous surfaces/context; 3=+draw textured quad;
4=+eglSwapBuffers; 5=+screen_post_window; log glGetError/eglGetError/rc.

## Quad stage crash root cause + fix (2026-12-23, blackberry-9395)
- With quad enabled, every app launch crashed at view destroy/WebProcess
  teardown: BB10 fatal signal 11 (SIGSEGV) in OpenGLES20.so, stack includes
  eglDestroyContext; slog2info shows KGSL 3D hang_check. Quad off: no crash.
- Stage 0 (texture color attachment only, no quadPresenter creation): no crash.
- Presenter creation bisect (BB10_QUAD_PART, stage=1):
  part 1 window/buffers: ok; part 2 + eglCreateWindowSurface: ok (5/5);
  part 3 + shader program: ok (5/5); part 4 + VBO: crash.
  Finer: part 41 glGenBuffers ok 3/3; part 42 glBindBuffer ok 3/3;
  part 43 glBufferData -> crash 3/3; part 44 +unbind -> crash 3/3.
  => glBufferData on the Skia GL context makes eglDestroyContext crash at
  WebProcess teardown (Adreno driver).
- Fix: removed the VBO entirely; presentQuad uses a client-side vertex array
  (static const float vertices[] passed to glVertexAttribPointer, GLES2).
  lib md5 14d071d902a4f7fc72ef4c441cb68d2f; app rebuilt/installed.
- After fix: stage 1 3/3 no crash; stages 2,3,4,5 3/3 each no crash, all
  end with "restore ok eglErr=0x3000".

## Step 3 presentation proof (2026-12-23, blackberry-9395, cycle_rebuild)
- Cause of screen_post_window EBUSY (errno 16): app was BACKGROUND
  (launcher PPS msg::start leaves fullscreen::0). Control app also got
  post rc=-1 background. When selfapp was foregrounded from the home-screen
  icon (fullscreen::<app pid>), quad stage 5 posted rc=0 errno=0 every frame.
- Dedicated window EGLConfig: Skia context config id=6 surfaceType=0x587;
  window config id=4 surfaceType=0x587 renderable=0x7 rgba 8,8,8,8.
  eglMakeCurrent with Skia context + window-config surface failed EGL_BAD_MATCH
  (0x3009). Fix: create presenter.context = eglCreateContext(display,
  windowConfig, skiaContext, ES2) and make that current for window surface;
  restore previous context/surfaces after.
- lib md5 ceec34b0... (shared window context; post diagnostics still present).
- Alternating-color page in round.html (red #e00/green #0a0/blue #00c every
  700ms), app launched by home-screen icon tap at (635,305). Panel captures:
  center/left/bottom all (238,0,0), (0,0,204), (0,170,0), (0,0,204), etc.
  WebProcess log: BB10 quad stage=5 post rc=0 errno=0 (No error).
  UI log still shows WPEToplevelBB10 render_buffer + post (SHM copy still on).
- Note: to recover home screen from Assistant welcome, terminating the
  foreground app process sys.search (pid from navigator state) returned home.

## Step 4: remove readback + UI SHM copy for quad path (in progress)

## Step 4 findings (2026-12-23/24, blackberry-9395)
- No-readback + UI copy/post skipped (lib 0e59c535): panel black. Added
  BB10_QUAD_SOLID debug switch (lib 5080831f): quad clear magenta, UI copy
  still skipped -> user visually confirmed magenta on phone; panel capture
  center (255,0,255). So the quad child window IS composited and direct
  posting works with no readback/CPU copy; black in texture mode was a
  texture/context issue.
- Root cause of black texture: our early return in sendFrame skipped
  ScopedGLContextCurrent(*skiaGLContext()), so presentQuad ran outside the
  Skia context and the shared context sampled an empty/unshared texture.
  Restoring a dedicated shared context still drew black in foreground solid
  test? No: solid mode was magenta; texture mode cross-context sampling was
  black. Fix direction: create the window surface with the Skia context's own
  EGLConfig and make the Skia context current with it (same-context ordered
  commands, no cross-context sharing). Reverted window-config/shared-context
  code; config id=6 surfaceType=0x587 renderable=0x7 rgba=8,8,8,8.
  Lib md5 eba76ea852b9ead0d2b92c5a37637fae; package repackaged.
- Current package install in progress (scp to /var/rootdata/app.bar was still
  transferring after a dropped tool result; lib installed on app is still
  5080831f solid build at 03:23).

## CRITERION 3 achieved: direct quad presentation with no glReadPixels / no CPU copy
- Latest fix (lib md5 7f8b959399bad7609f948958cbaf90ec, app installed 03:38):
  presentQuad uses the Skia GL context's own EGLConfig (id=6) and the Skia
  context itself for the window surface (no cross-context shared context),
  and unbinds GL_ARRAY_BUFFER before glVertexAttribPointer so the client-side
  vertex array is not treated as an offset into Skia's bound buffer.
- No-readback path active: RenderTargetSHMImage::didRenderFrame early-returns
  for quad; sendFrame logs "BB10 quad: sendFrame skipping glReadPixels" and
  skips the readback; WPEToplevelBB10::render_buffer logs "quad path active,
  skipped CPU copy/post" and returns without memcpy/screen_post_window; the
  frame/buffer-release IPC round trip still runs (WPEViewBB10 frame ready ->
  bufferRendered -> FrameDone).
- User visually confirmed: "app is foreground and flashing" (alternating
  red/green/blue page on the panel, direct EGL/Screen child window post rc=0).
- Earlier solid magenta test (lib 5080831f) also confirmed by user, proving
  quad child window composition and screen_post_window work with UI copy off.
- Pending verification: pull panel captures x1..x4 from the background capture
  job, confirm logs have 0 bitmap dumps / 0 UI render_buffer+post, post rc=0;
  then run 5-minute animation/scroll test and sync shell runtime lib.

## Criterion 3 verification evidence (2026-12-24, blackberry-9395)
Installed package lib md5 7f8b959399bad7609f948958cbaf90ec (installed 03:38).
Foreground app pid 91275307; WebProcess 91332741; quad=1 stage=5; no solid.
- 95 quad frames logged: every frame draw ok glErr=0x0, swap=1 eglErr=0x3000,
  restore ok; 69 posted rc=0 errno=0 while foreground; 26 post rc=-1 EBUSY
  after the screen auto-locked (background) - not while foreground.
- sendFrame skipped glReadPixels (logged for first 3 frames; no readback code
  path entered); 0 "BB10 send bitmap dump" / "BB10 cpu bitmap dump" lines.
- UI process: 0 WPEToplevelBB10 render_buffer/post lines (CPU copy/post
  skipped for first 3 frames logged, then silent); 0 UI copy per frame.
- 0 BB10 fatal signal lines; WebProcess alive after 95 frames.
- Visual: user confirmed "app is foreground and flashing" (alternating
  red/green/blue page). Note: root screenshot tool now returns all-black while
  the direct EGL quad window is visible on the panel (it captured colors when
  the UI SHM window was still being posted). If logs and screenshots
  disagree, user visual report is authoritative.
- Root cause of earlier black texture: client-side glVertexAttribPointer used
  Skia's still-bound GL_ARRAY_BUFFER (pointer treated as offset); fixed by
  glBindBuffer(GL_ARRAY_BUFFER, 0) before glVertexAttribPointer.

## 5-minute animation soak (in progress)
Continuous alternating-color page; periodic corner tap + display-on every 5s
to keep screen awake/foreground; counting post rc=0 frames, fatal lines,
bitmap dumps, UI copy lines.

## Deployed binary md5s (final criterion-3 build, blackberry-9395)
- libWPEWebKit-2.0.so.1.11.7: 7f8b959399bad7609f948958cbaf90ec
- WPEWebProcess: bc943213c83f52a925e9a22a966e2523
- WPENetworkProcess: 9fbaae7d6685cfe48e2277918bf0ff89
- libWPEInjectedBundle.so: 7db9d237b19ea0dcb930ed884882d0e9
- bb10-engine: 67c80afb06cafa7d51c68ef5994ac229
- Browser10Self.bar: f191d388254ef6ea3fa96712b90c636e
- selfapp main: 4b5f02b6c69a24488c6b96f2ba6e1fba
- 7f8b959 installed in app package at 03:38; shell runtime $D/lib still
  needs sync to 7f8b959 after soak.
- Source snapshots saved in .agent/engine-src (AcceleratedSurface.cpp,
  AuxiliaryProcessMain.h, ProcessLauncherGLib.cpp, WPEToplevelBB10.cpp,
  selfapp main.cpp/build.sh/bar-descriptor.xml); .cache/ is gitignored so
  root git repo does not track them.

## 5-minute soak result (2026-12-24, blackberry-9395)
- Continuous alternating-color animation (700ms cycle) on the direct quad path,
  no readback, no UI CPU copy; periodic corner touch/display-on to keep awake.
- Start post_rc0=93, end post_rc0=537 (+444 frames posted rc=0); 37 frames
  post rc=-1 EBUSY during brief screen-lock/background gaps.
- fatal=0, bitmap_dumps=0, ui_renderpost=0; sendFrame skip-readback and UI
  quad-path skip active; app pid 91275307, WPEWebProcess 91332741,
  WPENetworkProcess 91275378 alive; fullscreen=app pid, notLocked at end.
- Criterion 3 PASS: frames reach the panel via direct quad presentation with
  no glReadPixels and no CPU copy; page loop stays alive for 5 minutes.

## 5-minute soak result (2026-12-24, blackberry-9395, lib 7f8b959)
Two overlapping soak loops ran (280 s + 300 s) with continuous 700 ms color
animation and periodic corner tap/display-on to keep panel awake:
- 300 s soak: post rc=0 frames 93 -> 537 (delta 444), fatal 0, bitmap dump 0,
  UI render_buffer/post 0, skip_readback active (logged 3x), UI skip active
  (logged 3x). (37 post rc=-1 occurred only during brief screen lock periods;
  final state notLocked, app fullscreen 91275307.)
- 280 s loop: post lines 98 -> 513, fatal 0, bitmap 0, UI render 0, final
  post rc=0 errno=0.
- Processes alive at end: app 91275307, WPENetworkProcess 91275378,
  WPEWebProcess 91332741. App left running foreground with flashing page.

## Criterion 3 final status: PASS
- Frames reach panel directly from WebProcess EGL/Screen child window, quad
  stage 5 (window, EGL surface, program, glBindBuffer(0), client-side vertex
  array, draw, eglSwapBuffers, screen_post_window, restore previous surfaces).
- 0 glReadPixels on frame path; 0 CPU copy in UI process (render_buffer early
  returns; frame/buffer-release IPC round trip intact).
- User visually confirmed foreground flashing; snapshot tool cannot capture the
  direct EGL child window (returns black) so panel screenshots from this build
  are not valid evidence for this path.
- Deployed: app package md5 f191d388254ef6ea3fa96712b90c636e (lib 7f8b959),
  shell runtime synced next.

## Shell runtime sync (2026-12-24)
- $D/lib/libWPEWebKit-2.0.so.1.11.7 restored/synced from the installed app copy
  (identical final lib 7f8b959); phone cksum 2356716670 103837604 matches host
  cksum for host libWPEWebKit-2.0.so.1.11.7 (md5 7f8b959399bad7609f948958cbaf90ec).
  Symlinks .so/.so.1 intact; libEGL.so.2/libGLESv2.so.2 shims intact.


## Repo sync (2026-12-24)
- Tracked engine sources updated: `engine/platform/bb10/WPEToplevelBB10.cpp`
  synced to the final build; final WPE core files snapshotted in
  `engine/direct-rendering/` (AcceleratedSurface.h/.cpp,
  AuxiliaryProcessMain.h, ProcessLauncherGLib.cpp, WPEToplevelBB10.cpp, README).
- Docs updated: STATE.md current-status header, HUMAN.md, ENGINE-REQUIREMENTS.md
  (direct quad presentation + traps + fallback), DIRECT-RENDERING-OPTIONS.md,
  fallback/README.md; selfapp/build.sh final alternating-color script/round.html.
- Untracked test harnesses (`engine/controlapp`, debugapp binaries, tools,
  scripts), Brochure source (`brochure/`, build/runtime ignored), and `.agent`
  working memory are committed; old `brochure-cascades/`/`engine/app/`
  deletions committed on branch `direct-rendering`.

## Next-phase cleanup and browser-integration prep (2026-12-24)
- Removed debug scaffolding: web-start/step logs and forced default stderr
  redirect (AuxiliaryProcessMain optional BB10_WEB_STDERR only), spawn fd/fork
  diagnostics (ProcessLauncherGLib), BB10 quad stage/part/solid switches and
  per-frame stage/post/readback logs, bitmap PPM dumps, zero-copy pixmap window
  experiment, legacy RenderTargetDirectBB10 target, Skia/GLDisplay/ThreadedCompositor/
  LayerTreeHost/WPEToplevelBB10 debug prints, selfapp toggle-file logic.
- Direct quad path is now default (`BB10_PRESENT_QUAD=0` disables; default on)
  and only active for grouped views; ungrouped/headless views keep the SHM path.
- Per-view presenter: each AcceleratedSurface owns a QuadPresenter (Screen
  child window/EGL surface/program) instead of one global 720x720 static window.
  New IPC `AcceleratedSurface::SetQuadState(group, x, y, w, h, zorder, visible)`
  sent by AcceleratedBackingStore from the active WPEToplevelBB10;
  WPEToplevelBB10 emits `quad-state-changed` on geometry/position/zorder/visible/
  group changes and exposes get_visible/get_group_name. Presenter resizes
  (EGL surface + buffers) on size change, moves/z-orders/hides via Screen, and
  destroys its surface/window/context in willDestroyGLContext.
- Verified on blackberry-9395 with app package lib md5
  c405bb7b27a67f10986de553c36e223d (bar md5 7a9de2a6b1c9eed402640223f464ba86,
  main md5 f03d1d790981ffcc5dcca1e8cab3254f):
  - single view: `BB10 quad: presenter ready group=bbdebugapp geometry=0,0 720x720 z=1 visible=1`
  - second view live via API: `presenter ready ... geometry=0,240 720x480 z=5 visible=1`;
    hidden/shown; resized -> `resized geometry=0,300 400x300 z=5 visible=1`;
    destroyed -> no crash, WebProcess and first view stayed alive (views=1).
  - shell runtime $D/lib synced to c405bb7b (cksum 2664364255 103806872 matches host).
- Remaining engine tasks: scroll/high-FPS/video soak, other resolutions,
  GL snapshot path for quad mode, optional rare fork EBADF investigation.

## Quad-mode snapshot path (2026-12-24, blackberry-9395)
- Added synchronous `AcceleratedSurface::TakeSnapshot(RendererBufferIdentifier)`
  IPC (messages.in, didReceiveSyncMessage in AcceleratedSurface.h/.cpp). In
  quad mode the frame path still does no readback; on demand
  `AcceleratedBackingStore::takeSnapshot()` sends TakeSnapshot for the
  committed/pending buffer's id. The handler runs on the compositing run loop,
  finds the target in SwapChain (free or locked), binds its FBO, reads RGBA
  with glReadPixels, swizzles into the target's SHM bitmap, then returns ok;
  UI then runs saveBufferSnapshot as before. Non-owner targets return false.
- Build: `ninja -j4 WebKit WebProcess` succeeded. Final clean lib
  libWPEWebKit-2.0.so.1.11.7 md5 495b7096db5e6b8d7caed563c5241ed2,
  cksum 3233939323 103813964; WPEWebProcess md5 unchanged
  bc943213c83f52a925e9a22a966e2523, WPENetworkProcess unchanged
  9fbaae7d6685cfe48e2277918bf0ff89. No debug/self-test strings remain.
- Deployment note: installed app package has regular files for
  libWPEWebKit-2.0.so and libWPEWebKit-2.0.so.1 (not symlinks) plus
  .so.1.11.7; loader mapped .so.1, so updating only .so.1.11.7 left old code
  loaded. Updated all three package files (fresh inode + pathtrust) and shell
  runtime $D/lib/libWPEWebKit-2.0.so.1.11.7 to final 495b7096; verified
  cksum on phone matches host (3233939323 103813964) and /proc/<app>/mappings
  inode matches the deployed .so.1 file.
- Verification on blackberry-9395 (app foreground local round.html):
  - Engine snapshot API returned fresh alternating frames: 720x720 center
    pixels 238,0,0 -> 0,0,204 -> 0,170,0 across calls (engine uses DOM
    WebPage::takeSnapshot path).
  - Temporary self-test hook (now removed) exercised the new
    AcceleratedBackingStore::takeSnapshot/TakeSnapshot IPC on live quad
    frames: frame 1 pre-paint 0,0,0,0; frames 2-5 OK size=720x720 center
    238,0,0,255 (red), 0,170,0,255 (green), 0,0,204,255 (blue), 238,0,0,255
    (red), matching page colors. 0 fatal lines; app/WPEWebProcess/
    WPENetworkProcess alive.
  - Final clean lib relaunched: presenter ready group=bbdebugapp
    geometry=0,0 720x720 z=1 visible=1; 0 selftest/fatal lines; snapshot API
    response verified.
- Tracked snapshots updated in engine/direct-rendering/ (AcceleratedSurface
  .h/.cpp/.messages.in, AcceleratedBackingStore.cpp, README).
- Rebuilt host package selfapp/Browser10Self.bar (md5
  bf8d0f5b32bd10f5f0981fd784827c57) with final lib 495b7096; staged main
  f03d1d790981ffcc5dcca1e8cab3254f and libbb10engine.so
  14fd8cefb0ed936a97dcf9c9a018a7da match the installed app package cksums.

## Reboot investigation: baseline trigger (2026-12-24, blackberry-9395)
- Approved plan started. Baseline inventory saved under
  analysis/incidents/2026-12-24-9395/baseline/ (mappings, cache tree,
  meminfo, fonts, tools). App/WPE/Network map app-package libs, ICU,
  injected bundle and /base graphics/system libs from eMMC; writable state
  under appdata data/ includes HSTS sqlite, WebKitCache, CacheStorage,
  .local/share/wpe, tmp, debug-log.txt, logs/log.
- Controlled trigger: foreground app on local round.html, host telemetry
  polling 1/s, `loadURL id=1 http://192.168.0.100:8123/wiki.html` at
  06:30:20 GMT returned OK; phone dropped by 06:30:24; Reset 12 kernel
  0x100 at 06:30:26 GMT (vm_pageio@301, active aspace devb-sdmmc,
  faulting thread procnto-smp-instr 1-14), hard reset 06:30:27.
- Telemetry last sample 06:30:20: MemFree ~1.17 GB, Active(file) ~695 MB,
  Active(anon) ~232 MB, Dirty/Writeback 0; page-fault counters rose in app
  (+7 read/+3 write), NetworkProcess (+35/+104, map_size +1 MB) and
  WebProcess (+108/+3, map_size +2.1 MB). No OOM/memory pressure signal.
- Evidence archived as baseline/reset3-*; README updated.

## Reboot investigation paused; Stock Browser baseline (2026-12-24, blackberry-9395)
- H1 isolation results: H1a (XDG cache/data/config + TMPDIR in RAM) survived
  two foreground local wiki loads; H1b (TMPDIR only in RAM, XDG on eMMC)
  reset at 06:50:30 GMT (vm_pageio@301, WPEWebProcess thread, devb-sdmmc);
  H1c (XDG in RAM, TMPDIR on eMMC) survived with a WebProcess stall/restart
  then completed. H1d (cache-only) was paused before running at user request;
  WPE app stopped and test markers removed.
- Stock Browser (`sys.browser.gYABgJYFHAzbeFMPCCpYWBtHAm0`) baseline observed
  and archived under analysis/incidents/2026-12-24-9395/stock-baseline/:
  three app/native/browser processes (UI 49348809, idle helper 49348810,
  renderer 49479878); mappings from `/base` libwebkit/ICU/~99 libs plus
  `/base/usr/fonts/font_repository/monotype/*.ttf` and `/var/fontconfig`
  caches, app resources.rx; writable SQLite/cache under data/chrome and
  data/webviews including hsts.db, cookieCollection.db-wal, localstorage,
  database, cache f_4bc2c85 (363,745-byte wiki.html), data_0..3 — all on eMMC.
- Stock browser loaded the same local wiki page via bb.action.OPEN:
  server saw GET /wiki.html, /dot.gif, /favicon.ico; MemFree ~1.13 GB,
  Active(file) ~725 MB, Active(anon) ~241 MB; renderer map 79->141.6 MB,
  map_phys 4.5->38 MB, flt_read 1791->2088, flt_write 803->903; no reset.
  Earlier Bing HTTPS page also loaded; no reset.
- Stock background/locked: `fullscreen::0`, screenLocked; PIDs stayed alive,
  renderer map 138->129 MB / phys 35.8->26.8 MB, all fault counters froze,
  server logged no new requests, MemFree ~1.049 GB. Unlock resumed same page
  same PIDs with no reload; UI flt_write +40; no reset.
- Comparison: stock proves eMMC cache/SQLite writes, `/base` runtime/ICU and
  font/fontconfig mappings, and lock/unlock resume are stable. WPE differences
  remain: no font/fontconfig mappings, app-package runtime/ICU on `/apps`
  rather than `/base` rcfs, different cache layout, separate NetworkProcess,
  and direct-quad foreground-only behavior. Next step is to reproduce the
  stock behaviours in WPE before further mitigation changes.

## Stock-aligned WPE changes 1-3 (2026-12-24, in progress)
- Implemented fontconfig alignment: selfapp main sets
  FONTCONFIG_FILE=/base/etc/fontconfig/fonts.conf and
  FONTCONFIG_PATH=/base/etc/fontconfig (matching stock system config and
  /base font dirs). Since WPE's fontconfig 2.15 uses cache format cache-9
  while stock's cache files are cache-3, generated cache-9 files in
  /var/fontconfig for /usr/fonts/font_repository/dejavu and monotype using
  ARM fc-cache built from fontconfig 2.15 (`$D/bb10-fc-cache`). Verified on
  device: WPEWebProcess mappings include
  /base/usr/fonts/font_repository/monotype/SlatePro.ttf and both
  /var/fontconfig/*-le32d8.cache-9 files; no "No writable cache directories"
  error; only expected old-config warnings remain.
- Writable state: removed all RAM test markers and restored clean main.cpp
  hooks; deployed app runs with HOME/TMPDIR/XDG under appdata data/; HSTS
  sqlite updated on eMMC (07:45, 07:51). Reinstalled bar md5
  59abfccc2d8c6daa14cd026f3e798bf8 (main ca7dc11dd14728fe351ffb93e004903b,
  libbb10engine 6550502b9737ce55598ed1675a6bc7b8, libWPEWebKit 495b7096...).
  Also fixed apps-path dataDir derivation in selfapp main.cpp for installs
  without the appdata/app symlink.
- Implemented stock-like lifecycle in engine-service: 250 ms poll of
  /pps/services/navigator/state; once foreground has been seen, losing
  foreground/locking suspends views by hiding toplevels and calling
  wpe_view_set_visible(FALSE) (page hidden, drawing/compositor suspended,
  watchdog skipped, new navigations deferred); returning foreground remaps
  views, restores toplevel visibility, reschedules an idle repaint and
  resumes deferred navigations without reload. Verified build/log strings.
  Device verification of suspend/resume pending (phone went unreachable
  during the subsequent wiki test).
- Reproduced local wiki load in WPE with stock-aligned fonts/eMMC state at
  07:51:48 GMT: server got GET /wiki.html + /dot.gif; phone immediately
  became unreachable and did not return within ~10 min. No reset record
  collected yet; if it was the same vm_pageio reset, fontconfig/eMMC alignment
  alone did not prevent it. Need phone back to collect reset5 evidence and
  test lifecycle lock/unlock.

## Post-change reset 5 investigation (2026-12-24)
- After stock-aligned fontconfig + eMMC writable state, local wiki load in
  WPE at 07:51:48 GMT still led to kernel reset: Reset 12 at 07:51:53
  (vm_pageio@301, S/C/F=5/4/3) and hard reset 07:51:54. Preserved ring active
  aspace is `base/usr/sbin/net_pps` (previously `devb-sdmmc`), faulting
  thread procnto-smp-instr 1-10, plus telemetry pidin thread. App log ends
  normally; no lifecycle suspend lines. Evidence archived as baseline/reset5-*.

## Reset 6 and network-path isolation (2026-12-24)
- Verified lifecycle suspend/resume on device: logs show
  `view 1 suspended (background/locked)` and `view 1 resumed (foreground)`
  while the loaded standalone HTML page stayed alive and retained title/state.
- Isolation: file:// wiki was loaded as plain text (no reset). loadHtml of
  full 363,825-byte wiki HTML with data-URI images (no HTTP) rendered
  correctly (title BlackBerry 10 - Wikipedia), WebProcess map grew
  149->197 MB / phys 19.8->33.1 MB, no reset.
- Loopback HTTP test: on-phone server on 127.0.0.1:8123 serving wiki + dot.gif;
  loadURL at 08:20:17 GMT foreground; Reset 12 kernel at 08:20:20 GMT
  (vm_pageio@301, active aspace devb-sdmmc, faulting thread WPEWebProcess),
  hard reset 08:20:21. App log normal; loopserver log only listening.
  This points at the HTTP/navigation path via WPE network stack/WebProcess,
  not HTML rendering alone, WiFi/net_pps, or external network.
- Evidence archived as baseline/reset6-* and telemetry-filewiki*; loopserver
  source added under engine/tools.

## Reset 7 loopback standalone test + static comparison (2026-12-24)
- Loopback HTTP of standalone wiki HTML (no subresources, data-URI images) at
  08:29:55 GMT foreground caused immediate network drop/reset; phone still
  unreachable 08:38, reset record pending collection. Device load tests stopped.
- Static comparison: loadHtml -> WebPageProxy::loadData -> WebPage::LoadData
  directly to WebProcess (no NetworkProcess/HTTP). loadURL HTTP ->
  WebPageProxy::loadRequest -> WebProcess WebResourceLoader ->
  WPENetworkProcess (libsoup/GIO/GLib) -> IPC response chunks. QNX build:
  HAVE_SHM_ANON=0, HAVE_LINUX_MEMFD_H=0; SharedMemoryUnix uses shm_open fallback
  + shm_unlink; ConnectionGLib uses QNX SOCK_DGRAM socketpair; IPC bodies
  >4 KB use out-of-line SharedMemory. NetworkProcess/WebProcess still map
  libsoup/glib/gio/libWPEWebKit from `/apps` qnx6 while stock maps runtime/ICU/
  fonts from `/base` rcfs.

## Reset 7 evidence (2026-12-24)
- Collected reset7: kernel reset at 08:29:58 GMT, hard reset 08:29:59;
  vm_pageio@301, active aspace devb-sdmmc, faulting/other thread
  WPEWebProcess pid 14536848; app log normal; telemetry last 08:29:55.
  Loopback standalone HTML without subresources triggered it.

## Step 1 static verification + Step 2 RAM runtime staging (2026-12-24)
- Step 1 confirmed: loadHtml uses WebPageProxy::loadData directly; HTTP uses
  WebPageProxy::loadRequest -> WebResourceLoader/NetworkResourceLoader ->
  WPENetworkProcess (libsoup3/GLib/GIO; no libcurl backend in WPE 2.54 tree).
  QNX shared-memory/IPC path is RAM-backed shm_open; stable loadHtml uses same
  IPC, so it is not the distinguishing trigger. Stock maps libcurl/libssl/
  libcares from /base; WPE maps runtime/network libs from /apps qnx6.
- Implemented flat RAM staging in selfapp main.cpp: 17 runtime/network files
  (libWPEWebKit, WPEWebProcess, WPENetworkProcess, injected bundle, ICU,
  CA bundle, libbb10engine, glib/gobject/gio/gmodule/gthread/girepository,
  libsoup3/nghttp2/psl, GIO TLS module in /dev/shmem/var/tmp), with
  STAGE_ID-based reuse and package fallback. Added STAGE_ID asset; build.sh
  hashes runtime libs/executables for STAGE_ID.
- Deployed candidate 1 bar md5 faee0f399d2b97e43b02fc1b03d45863 (installed
  main cksum 4006861953 54800; libWPEWebKit cksum 3233939323 103813964;
  libbb10engine cksum 2019802261 679432).
- Verified on device: stage complete (17 files), /dev/shmem/var held all
  files; mappings for app/NetworkProcess/WebProcess moved to /dev/shmem/var
  (only /apps/.../native/main remains in UI process; no /apps mappings in
  Network/Web processes). Proof archived baseline/ramstage1-verification.txt.
- Controlled loopback standalone HTML load at 09:53:56 GMT returned OK; phone
  unreachable by 09:54:04; telemetry last sample 09:53:55 showed rising page
  faults in all three WPE processes. So RAM-staged runtime alone still resets.
  Reset 8 system/kring logs pending phone recovery.
- Next candidate (built, not yet tested): redirect WPE
  XDG_CACHE_HOME/XDG_DATA_HOME/XDG_CONFIG_HOME to /dev/shmem/var (non-creatable
  wpe subdirs) so WebKit HSTS/cache/cookie stores fail closed off eMMC (H1a/
  H1c survived with XDG on shmem). Bar md5 f16e620de1da3ab38ad252dd9e1e2d1f,
  main md5 2a3a43f42fe3da9bcc8635e5ffe32792 cksum 3011807461 54896.

## Reset 8 collected (2026-12-24)
- Reset 8 collected at 17:28 GMT (phone powered on): Reset 12 kernel at
  09:53:58 GMT (vm_pageio@301, active aspace devb-sdmmc, faulting thread
  `/dev/shmem/var/WPEWebProcess` pid 18837637), Reset 13 hard reset 09:53:59.
  App log normal; telemetry last 09:53:55. Evidence:
  baseline/reset8-{system.info,kringbuffer.tmp,app-logs.log,telemetry.log} and
  README section. Runtime staging alone does not fix the reset.
- Deployed candidate 2 (XDG_CACHE_HOME/XDG_DATA_HOME/XDG_CONFIG_HOME=
  /dev/shmem/var) bar f16e620de1da3ab38ad252dd9e1e2d1f, main cksum
  3011807461 54896, STAGE_ID 652da40b0c343c205b87cedba6cf1a23. Device is
  unlocked/foreground app pid 18370690; process env confirms XDG vars set;
  /dev/shmem/var/wpe directory appeared under the shmem base. Staging
  complete 17 files. Next: controlled loopback HTTP load.

## Solution verified: XDG state off eMMC (2026-12-24)
- Candidate 2 (XDG_CACHE_HOME/XDG_DATA_HOME/XDG_CONFIG_HOME=/dev/shmem/var)
  fixed the reset. With the same RAM-staged runtime, all WPE state dirs were
  created under /dev/shmem/var/wpe (CacheStorage/storage/mediakeys salts);
  eMMC .cache/wpe files kept old mtimes; no reset occurred.
- Verified foreground: 17:34:36-17:35:18 loopback wiki_standalone (x2) and
  wiki.html+dot.gif, 17:36:02 example.com, 17:36:50 + 17:37:11 reddit; then
  fresh relaunch 17:38:19-31 five forced-200 wiki loads and 17:38:35 reddit,
  plus 20s soak. All pages rendered with correct titles, same PIDs, health OK,
  MemFree ~1.0 GB; latest system.info reset remains Reset 13/09:53:59.
- Deployed/verified binaries unchanged from candidate 2: bar md5
  f16e620de1da3ab38ad252dd9e1e2d1f, main md5
  2a3a43f42fe3da9bcc8635e5ffe32792 cksum 3011807461 54896, libWPEWebKit md5
  495b7096db5e6b8d7caed563c5241ed2, libbb10engine md5
  6550502b9737ce55598ed1675a6bc7b8, STAGE_ID
  652da40b0c343c205b87cedba6cf1a23. Evidence under
  analysis/incidents/2026-12-24-9395/baseline/ramxdg1-*.
- Tradeoff: WPE website data/cache/HSTS/cookie state is RAM-only and resets
  on reboot; eMMC fonts/fontconfig, /base runtime libs and appdata logs remain
  as before. Phone left foreground with the app running and no reset.

## Cookie persistence on eMMC verified; HSTS/cache tree on eMMC resets (2026-12-24)
- Added optional cookie persistent-storage hook in engine-service.cpp:
  when BB10_WPE_COOKIE_STORAGE is set, it calls
  webkit_cookie_manager_set_persistent_storage(..., SQLITE) on the default
  network session's cookie manager. selfapp main sets it to
  $HOME/.local/share/wpe/cookies.sqlite on appdata eMMC while keeping
  XDG_CACHE_HOME/XDG_DATA_HOME/XDG_CONFIG_HOME=/dev/shmem/var.
- Cookie-on-eMMC test (18:43-18:46): cookies.sqlite created/updated on eMMC
  (8192 bytes at 18:43/18:44); cookie_test.html set wpe_emmc=1, title
  "Cookie set:wpe_emmc=1"; wiki_standalone and wiki.html+dot.gif loaded, phone
  stayed up; after app restart moz_cookies still had
  192.168.0.100|wpe_emmc|1; HSTS still on shmem/cache off eMMC. No reset.
- Cache-tree-on-eMMC test (XDG_CACHE_HOME unset -> HSTS/WebKitCache/CacheStorage
  on appdata eMMC, cookies eMMC): first HTTP wiki load at 18:52:28 caused
  kernel reset at 18:52:34 (0x100, vm_pageio@301, active aspace devb-sdmmc,
  faulting thread WPENetworkProcess 571748592-1); hard reset 18:52:36.
  Evidence archived baseline/reset9-*. So keep the cache/HSTS tree off eMMC.
- Briefly built an isolated BB10_WPE_HSTS_DIR WPE experiment (libWPEWebKit
  md5 b4ef42b5...), then reverted it and restored the verified libWPEWebKit
  495b7096db5e6b8d7caed563c5241ed2 (cksum 3233939323 103813964); final config
  has no HSTS override.
- Final cookie-only build/deploy verified 20:06-20:08: bar md5
  47404f1ff53821508dc2e66bcb3554a0, main cksum 1761155357 55048 (md5
  ae740da6619f820851433f8975525866), libbb10engine cksum 1263225051 679836
  (md5 8c3554f88b4d3502c1004e06ed6b1547), STAGE_ID
  83eeca9eabab5b25d223cd06c824c495. cookie_test set wpe_final=1, wiki_standalone
  x2 and Reddit loaded with correct titles/health; cookies.sqlite on eMMC
  contained wpe_final, wpe_emmc and Reddit cookies; after killing/relaunching
  app, cookie_read.html title was "Cookie read:wpe_final=1"; no reset.
