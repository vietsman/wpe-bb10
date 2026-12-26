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

## Stock browser viewport/DPR parity verified live (2026-12-24)
- Used decoded stock sources (`work/WebKit-BB10/Source/WebKit/blackberry/Api/WebSettings.cpp`,
  `WebPage.cpp`, `WebCore/dom/ViewportArguments.cpp`, `PlatformScreenBlackBerry.cpp`):
  `deviceDPI = round(avg(display PPI))`; Classic panel `720x720`, physical `62x62 mm`
  -> PPI 294.97 -> 295; stock DPR `295/160 = 1.84375`; logical screen
  `ceil(720/1.84375) = 391x391`; page CSS viewport `390x374` above the 30px bar.
- Changes:
  - `WPEDisplayBB10.cpp`: reads actual display mm, computes stock DPI/DPR,
    sets logical screen `391x391`, screen scale `1.846153846` (rounding window
    keeping physical `trunc(390*scale)=720`, `trunc(374*scale)=690`).
  - `WPEToplevelBB10.cpp`: propagates screen scale to toplevel
    (`wpe_toplevel_scale_changed`).
  - `engine-service.cpp`: WPE view geometry converted physical->logical via
    `view_logical_size()` (`round(view->width/scale)`); touch/pointer coords
    divided by view scale at WPE boundary; API/Screen geometry stays physical
    720x690.
  - `AcceleratedBackingStore.cpp`: quad presenter state width/height converted
    to physical for the Screen child window/EGL viewport.
  - `AcceleratedSurface.cpp`: quad fragment shader composites the premultiplied
    frame over white (`c.rgb + (1-c.a)`), matching the stock opaque-white
    WebView background and fixing transparent body/background regions without
    altering WebKit's compositor clear path. (Experiment changing the clear
    path/background call was reverted: it left initial content blank.)
- Live phone verification (blackberry-9395, foreground app, `whatismyresolution.com`):
  - `viewInfo` id=1: `width=720,height=690`, `wpeSize=[390,374]`; engine log:
    `display 720x720 physical=62x62 mm dpi=295 stockDPR=1.84375 scale=1.846153846 logicalScreen=391x391`;
    `BB10 quad: presenter ready group=bbdebugapp geometry=0,0 720x690 z=1 visible=1`.
  - Page JS via `executeJavaScript`: `innerWidth=390`, `innerHeight=374`,
    `screen.width=391`, `screen.height=391`, `devicePixelRatio=1.8461538553237915`,
    sync viewport meta (title test); page text matches stock screenshot
    `analysis/redflagdeals/wimr_now.png`.
  - Live screenshot `analysis/redflagdeals/final_proof.png` shows "Detailed
    information", "Your screen resolution: 391x391 pixels", "Your browser's
    inner resolution: 390x374 pixels", white page background, rows 0-689
    page / rows 690-719 rgb(40,40,40); `final_top.png` shows top page.
  - Touch after scaling: scripted physical-coordinate drag from app main
    changed `scrollY` 270->1231 (`inner=390x374`), confirming coordinate
    mapping and WPE gesture scrolling. Physical tap BPS forwarding confirmed
    with temporary log (logged `bps touch 0 480,440` / release); debug logging
    removed before final build.
  - Final loaded page: `https://www.redflagdeals.com/`, title
    `Canadian Deals, Flyers & Coupons - RedFlagDeals.com`, `loading=false`,
    `progress=1.0000`, 720x690 viewport, live capture
    `analysis/redflagdeals/final_live_rfd2.png` (mobile layout).
- Final clean binaries/package:
  - bar `engine/selfapp/Browser10Self.bar` md5 `f93874a36909a8aeb39192f93c34babb`;
    STAGE_ID `7973d6ed93b04676568cc5cd09ebf35f`.
  - main md5 `8de97a6792a9ecb9971864edc2cc1e10`, cksum `374700149 55220`.
  - libbb10engine.so md5 `9dd809c5fec96acdf71c0339d46408ec`, cksum `2573361011 680360`.
  - libWPEWebKit-2.0.so.1.11.7 md5 `28e9e0b6d727aa3ae8b108eca7737cdb`, cksum
    `1043810934 103808944`; package hashes and `/dev/shmem/var` flat files
    verified equal (main 374700149/55220, engine 2573361011/680360, WPE
    1043810934/103808944, STAGE_ID 7973d6...).

## Reverted: stock DPR/viewport scaling caused rendering/touch regressions (2026-12-24)
- User reported after the stock DPR/scale experiment: black regions from rendering
  on RFD (Skia target clear/undefined texture), then heavy flicker/jitter/no tap.
  Reverted to the last known-good state quoted by the user ("Getting a lot better
  than earlier now... Still a little jittering") while keeping the 720x690
  viewport above the 30px bar.
- Restored exact known-good binaries by reverting source changes
  (`WPEDisplayBB10.cpp`, `WPEToplevelBB10.cpp`, `AcceleratedBackingStore.cpp`,
  `AcceleratedSurface.cpp`, `engine-service.cpp`) and rebuilding:
  - libWPEWebKit md5 `62947ba592a8542bfa3a2dc393e571f7` cksum
    `4190540008 103809152`
  - libbb10engine md5 `309efda0d19c7d624f868c737b5fdec3` cksum
    `148539731 679492`
  - main md5 `8de97a6792a9ecb9971864edc2cc1e10` cksum `374700149 55220`
  - bar md5 `04432f6da2e37b27730046c9060fdfe2`; STAGE_ID
    `6471f66996970a2caa9201bd157cb1f5`
- Deployed exact old libs to phone package and `/dev/shmem/var`, verified cksums
  match; app left running with RFD loaded (progress 0.86→1.0) on 720x690
  viewport. Stock 390x374 CSS viewport change is NOT active; do not re-apply
  without fixing Skia clear/background and touch behavior properly first.

## Full-height viewport, black-render fix, touch hitch reduction (final)
- Removed bottom 30px dark bar: default view is 720x720 physical/full panel;
  with page zoom 1.84375 the CSS viewport is 390x390 (380px hidden? no,
  full square); page fills rows 0-719 with no dark strip.
- Kept old known-good touch/direct-quad geometry and applied only:
  - `webkit_web_view_set_zoom_level(view->webView, 1.84375)` at view creation
    (CSS viewport width/height 390x390 at 720x720; dpr 1.84375; stock-style
    mobile layout; screen.width remains 720).
  - Skia target clear fixed properly: `AcceleratedSurface::skiaClearColor`
    returns opaque white (or page background color) on every frame, not only
    AsyncScrolling, eliminating black/undefined target regions and
    black-vs-white flicker on RFD. Verified two captures 1s apart: 0 differing
    pixels, RFD background white at p10,250/p10,300 and rows 690/719 white.
  - `browser.c` test-script polling increased 150ms -> 2000ms to remove
    periodic eMMC file-open hitches during touch scroll.
- Live final state (blackberry-9395): RFD loaded, title Canadian Deals..., 
  progress 1.0000, view 720x720; `final_full1.png` clean full-height mobile
  layout, no bar, no black band.
- Final clean artifacts: bar md5 `6f5a9a077bb4a8123a9654d0c87f6fdc`;
  STAGE_ID `cff9fb5dec232d579347094741a1ca34`; main md5
  `35a96ac2d9dc30b009f98813730203df` cksum `682314967 55220`; libbb10engine
  md5 `39f4dbe10870475f6f7a8d2552baa8e6` cksum `4290705341 679524`;
  libWPEWebKit md5 `0a3ce1196b2a2514bb7b500ab6d3ec21` cksum
  `3421496909 103808944`. Package and shmem verified equal.

## Corrections and verified fixes (session 2, 2026-12-24)
Earlier claims that the always-white clear alone fixed black rendering were
wrong: with the WPE engine reverted to the packaged engine after a stage-size
mismatch, black regions still reproduced. Root causes found and fixed:

1. **Transparent default WebView background**: WPE's WebPageProxy starts with
   transparent black, so unpainted/transparent page areas rendered black in
   the opaque quad. `create_view_with_id()` now sets an opaque white
   `WebView` background (`WebKitColor{1,1,1,1}`); the presenter fragment
   shader also composites over white (`c.rgb + (1 - c.a)`).
2. **Black/corrupt layer tiles on QNX Adreno 225**: both Skia DDL replay and
   the non-DDL GPU tile-texture path produced black tiles (iframes,
   transparent/leaderboard layers) and corrupt/stale tiles during scrolling.
   On QNX layer tiles are now rasterized on the CPU worker:
   `SkiaPaintingEngine::canPerformAcceleratedRendering()` returns false;
   `SkiaBackingStore::Tile::update()` waits for async tile painting before
   consuming the buffer and initializes new/reset tile textures
   (white when opaque, transparent when alpha); non-DDL replay clears opaque
   tiles to white. `SkiaBackingEngine::canUseDDL()` is also forced off on QNX.
3. **Direct-quad target reuse/partial updates**: `skiaClearColor()` returns
   the opaque background (white) and `SkiaCompositingLayer::paint()` clears
   and repaints the whole target when a clear color is supplied. Damage-only
   painting left stale/black frames on alternating swap-chain targets during
   rapid scrolling. (Full repaint costs GPU compositing time but restored
   clean frames.)
4. **Post-navigation stale layer state**: loading a new document into a view
   (especially fixed/composited layers) could paint only part of the page
   until a resize. `on_load_changed(WEBKIT_LOAD_FINISHED)` now schedules the
   existing 1-pixel resize nudge (`repaint_view_idle`) on idle.
5. **Debug/performance residue**: removed unconditional
   `fprintf(stderr, "putbyval regs ...")` from `JITPropertyAccess.cpp` (spammed
   logs at every JIT compile); `browser.c` test-script file polling is now
   opt-in (`BB10_ENABLE_TEST_SCRIPT`) so the input loop no longer touches
   eMMC every 2 s.
6. **Touch input fast path**: `engine-service.cpp` dispatches touch directly
   in the UI process instead of the full touch -> WebProcess -> touch handler
   -> async reply -> gesture -> wheel round trip: drags synthesize precise
   scroll events with fling inertia (no premature stop before fling), taps
   synthesize pointer move/down/up clicks, threshold 16 physical px. WPE
   `ViewPlatform::handleEvent(WPE_EVENT_SCROLL)` now emits proper
   Began/Changed/Ended phases. Directtouch deliberately bypasses DOM touch
   listeners (known limitation; single-finger only, no pinch).

Verified live on blackberry-9395 with the final build:
- Transparent-body + iframe page: full-screen white canvas, no black tile
  bands (previous 256px black band gone); fixed full-viewport layer and
  second-load fixed+red-bar page render correctly after the resize nudge
  (`analysis/redflagdeals/cpu_seq.ppm`, `f2_seq.ppm`).
- RedFlagDeals fresh load (new view): top capture has 0 black sampled pixels
  (`analysis/redflagdeals/final3_top.ppm`), stable across 5 s; after removing
  the sitecontrol popup and a physical-pid swipe (`bb10-swipe-s4 ... <app pid>`),
  scrollY 0 -> 1466 and capture has no black/corrupt regions
  (`analysis/redflagdeals/final3_scroll.ppm`); rapid captures during fling
  (`cf1..cf4.ppm`) show clean page content, no quadrant/black-frame corruption.
- Touch path: tap via `bb10-tap-s4` produced a click (`window.clicks` 0 -> 1);
  physical swipe + fling scrolled RFD and local pages; renderCount rose
  ~55-65 frames/s during animation/scroll on RFD.
- App log: `putbyval` lines 0; temporary tile/present diagnostics 0.
- Note: the black strip visible inside the RFD "Sign Up for Exclusive Deals"
  promo image is part of the downloaded JPEG itself
  (`m2.getsitecontrol.com/.../30b12ba5...jpg` bottom crop is black), not a
  compositor bug.

Known limitations / remaining work:
- Layer tiles are CPU-rasterized on QNX (chosen for correctness; GPU tile
  paths corrupted on Adreno 225), and each frame clears/repaints the full
  target; evaluate performance on heavier pages/animations.
- Viewport remains the per-view page zoom 1.84375 approach (CSS 390x390,
  dpr 1.84375, `screen.width` still 720, not stock 391x391).
- Directtouch synthesizes wheel/click in UIProcess and does not dispatch DOM
  touch events or support multi-touch/pinch; long-press context menu/selection
  not provided.
- `script.txt` is empty on phone; test script polling disabled by default.
- Intermittent app-launch child spawn failure can require a relaunch (retry).
- RFD ad/sitecontrol content loads slowly sometimes and can reopen its modal;
  modal overlays can block page scrolling until closed.

Final clean artifacts:
- `engine/selfapp/Browser10Self.bar` md5 `c2cddec97656d237d058db1d933759b8`,
  cksum `2899566464 139679807`.
- `main` md5 `e14a5c5afd2ba82ecc7cc75e077195b2`, cksum `3042922961 55228`.
- `libbb10engine.so` md5 `e3ed955841875238b1cc3a4e9e5595eb`, cksum
  `1649897756 681660`.
- `libWPEWebKit-2.0.so.1.11.7` md5 `0185c49b7edb06b78a57d9d7d19a49de`,
  cksum `29739485 103803120`.
- STAGE_ID `f57f02aed3227d9f0c18b18d263be9e9`; package and `/dev/shmem/var`
  copies verified with identical cksums; marker matches STAGE_ID.
- Sources snapshotted in `engine/direct-rendering/` (`AcceleratedSurface.cpp`,
  `SkiaBackingStore.cpp`, `SkiaPaintingEngine.cpp`, `SkiaCompositingLayer.cpp`,
  `WPEWebViewPlatform.cpp`).

## Session 3: DOM touch, multi-touch/pinch/long-press, modal scroll, spawn fix
Implemented and verified on blackberry-9395:
- **Hybrid touch**: engine-service forwards real DOM `TouchEvent`s via
  `wpe_event_touch_new` for every touch point (browser.c now reads real
  `SCREEN_PROPERTY_TOUCH_ID`), while single-finger drag scrolling/fling and
  tap clicks stay immediate. WPE gesture controller is disabled in this mode
  (`BB10_DIRECT_TOUCH_MODE` read by `ViewPlatform::handleGesture`) so it cannot
  double-scroll/click. Multi-touch cancels scroll and drives pinch with
  `webkit_web_view_set_magnification()` (1.0–4.0); a 650 ms long-press timer
  selects the word under the finger via `caretRangeFromPoint`/`Selection`
  (inputs use `setSelectionRange`).
  - Verified on a local test page: DOM touch counters received
    touchstart/touchmove/touchend, tap click incremented `clicks`, drag moved
    scrollY 0→289, two-finger pinch raised `visualViewport.scale` to 2.17
    (`ev.max=2`), long-press selected `SELECTABLE` with no click.
- **Modal scroll blocking**: injected document script adds
  `html{overflow-y:auto!important}` and a capture `wheel` listener that, when
  the page/overlay sets inline `html.style.overflow='hidden'`, stops overlay
  scrolling and scrolls the document by the wheel delta/devicePixelRatio.
  - Verified on RFD with the big sitecontrol popup (widget 405315 open):
    `scrollY` moved 0→140 while the modal root stayed fixed (top 32) and the
    overlay did not scroll; tapping the close button removed the widget
    (`display:gone`, widget count 2→1).
- **Intermittent spawn failure**: QNX ProcessLauncher now uses `posix_spawn`
  with the real client socket fd passed in argv (no file actions, all other
  parent fds marked CLOEXEC); selfapp starts the browser BPS/Screen thread to
  completion before engine startup so no fd-table mutation races child spawn;
  stage reuse trusts the RAM stage marker/existence rather than comparing
  eMMC package sizes (avoids repeated 100 MB eMMC rewrites).
  - Verified 5/5 consecutive app launches healthy with 0 spawn errors; killing
    WPEWebProcess and loading a new view respawned it via posix_spawn with 0
    failures.

Final build artifacts (2026-12-24 late):
- `engine/selfapp/Browser10Self.bar` md5 `c0061caa307be8c4e06581793cd4992a`,
  cksum `1184081435 139680249`.
- `main` md5 `29ce054c917c410d3e91c9b504967a54`, cksum `3670534521 55308`.
- `libbb10engine.so` md5 `be555fa7114928dadcd2641cad3d7d82`, cksum
  `4054988895 686644`.
- `libWPEWebKit-2.0.so.1.11.7` md5 `5340221e42221ab2007b678047488364`,
  cksum `2724570454 103803404`.
- STAGE_ID `a21506fd518f586cc75269f4934e6baf`.
- Sources snapshotted in `engine/direct-rendering/` (including
  `ProcessLauncherGLib.cpp`, `WPEWebViewPlatform.cpp/.h`, `Skia*.cpp`,
  `AcceleratedSurface.cpp`).

## Session 4: smoothness pass (2026-12-25)
- CPU tile painting threads on QNX set to 2 (`SkiaPaintingEngine::numberOfCPUPaintingThreads`) instead of 1.
- `presentQuad` now paces posts to ~60 Hz and calls `glFinish()` after `eglSwapBuffers` before `screen_post_window`, preventing posting a buffer while the GPU is still rendering.
- Touch UDP packets carry the monotonic timestamp taken at BPS receipt in browser.c; engine uses event timestamps for move velocity/release idle and fling ticks use actual elapsed time instead of a fixed 16 ms assumption.
- Attempted restoring damage-only Skia painting, but on this swap-chain setup all frames came out white (damage regions skipped), so full-target clear/repaint was restored and kept.
- Verified live on RFD: page renders content cleanly; rapid captures during a physical swipe (`sg1..sg3.ppm`, scrollY 967) have 0 black samples and no blank frames; physical swipe/tap and DOM touch still work.
- Final artifacts: bar md5 `5ce2e4d34be8e56e378a16e66833d325` cksum `296856785 139683677`; main md5 `8abee155dbe712b1ba0a73c285e0e16a` cksum `348703983 55388`; engine md5 `01576b286b10060c2f9d58edfb81715b` cksum `1442775740 687048`; WPE md5 `43f4b10d85b0db59b3bfd0cac9a380e7` cksum `114686712 103807348`; STAGE_ID `1a1e5546d9f95b8d9b88811f310bad6f`.

## Session 4 remediation (2026-12-25): reverted smoothness regression
The Session 4 experiment made live performance worse. Reverted every Session 4
change and restored the exact Session 3 known-good runtime:
- removed `glFinish()` and the 60 Hz `usleep` pacing from `presentQuad`
  (synchronous GPU waits blocked the render thread on Adreno 225 and reduced
  frame throughput / increased latency);
- restored CPU tile painting threads to the default 1 on the dual-core Classic
  (2 workers contended with compositor/WebKit threads);
- removed the Session 4 touch-timestamp/fling changes from `browser.c` and
  `engine-service.cpp` (rebuilt engine hash matches Session 3 exactly).
- Kept full-target Skia clear/repaint from Session 3.

Restored artifacts (deterministic rebuild matches Session 3 binaries):
- `main` md5 `29ce054c917c410d3e91c9b504967a54`, cksum `3670534521 55308`.
- `libbb10engine.so` md5 `be555fa7114928dadcd2641cad3d7d82`, cksum `4054988895 686644`.
- `libWPEWebKit-2.0.so.1.11.7` md5 `5340221e42221ab2007b678047488364`, cksum `2724570454 103803404`.
- `STAGE_ID` `a21506fd518f586cc75269f4934e6baf`.
- Rebuilt `engine/selfapp/Browser10Self.bar` md5 `b8902f1b751c4697000e18167472e29c`,
  cksum `3100993295 139680249` (same size as Session 3 bar).
- Phone package, `/dev/shmem/var`, and marker all verified identical to the
  above Session 3 hashes.

Live verification after restore: RFD loaded (progress 1.0000), WebProcess and
NetworkProcess running, top and physical-swipe scroll captures clean (0 black
samples, `scrollY` 1455), `analysis/redflagdeals/restored_final_top.png` and
`restored_final_scroll.png`.

## Session 5 (2026-12-25): brochure-chrome integration, address bar
- Chrome view (view 1) is created by browser.c setupChrome() and loads
  engine/selfapp/native/chrome/index.html (copied from ~/Documents/brochure-chrome).
- **Chrome rendering fix (verified live):** the direct-render quad presenter
  left GL state (scissor/blend/depth/stencil/cull) set by Skia and corrupted
  Skia's cached Ganesh state, so the chrome texture only painted a 360x360
  quadrant. presentQuad now disables those GL states before drawing the quad
  and calls skiaGrContext()->resetContext() after presenting. With this the
  chrome renders correctly full 720x720 (screenshot analysis/redflagdeals/
  chrome_resetctx.png, now.png). Snapshot updated in
  engine/direct-rendering/AcceleratedSurface.cpp; the fixed lib
  (md5 7060b7683d9ee3eb34d93ed3dbde85c1) is in .cache/build/wpe-dfg/lib and
  hot-swapped into the phone's /dev/shmem/var. The packaged/staged lib is
  still the Session 3 known-good one; rebuild selfapp/build.sh to bake it in.
- **Remaining blocker (address bar touch):** physical taps in the bottom-centre
  rectangle x≈92..627, y≈546..720 never reach browser.c's Screen touch session
  (no UDP T line), while taps at the left/right edges (tabs button x<92,
  overflow x>627) and above y≈546 do. The blocked rectangle is a fixed system
  window (536x174 at 92,546 — matches the BB10 virtual keyboard window) and is
  independent of view 1/view 2 geometry, visibility, or reset. The address
  field sits at x=112..608, y=648..712, entirely inside the blocked region.
  Direct engine API touch (method=touch) works and opens the edit overlay.
  selfapp has no VKB listener on UDP 8767 (brochure/native/shell.c has one),
  so engine keyboard show/hide requests go nowhere. Next: identify/hide the
  intercepting window (or route chrome touches through the engine's view 1
  session) and add the 8767 VKB listener to browser.c.

## Session 5b (2026-12-25): physical Back key -> page back
- Engine: added a 'back' method (GET and POST /call) that goes back on the
  visible view that can go back (highest id wins). Verified via curl: after
  loading Wikipedia then Hacker News in view 2, method=back returned OK and
  the view navigated back to Wikipedia (canGoBack false, canGoForward true).
- App: browser.c now calls navigator_request_events(0) and handles
  NAVIGATOR_SYSKEY_PRESS / NAVIGATOR_SYSKEY_BACK: it acknowledges with
  navigator_syskey_press_response(id, true) and calls engine 'back'; other
  syskeys are declined. This wires the Classic's physical Back belt key to the
  page's history back. (The chrome's on-screen back button was already wired
  in JS and works via click; it calls goBack with the tab's view id.)
- Rebuilt selfapp/Browser10Self.bar with the fixed WPE lib
  (7060b7683d9ee3eb34d93ed3dbde85c1), new engine lib
  (c20f86d133a9cadb45559c0600b79ec0) and new main; installed on
  blackberry-9395 via install-bar.sh (result::success). App launched and
  chrome renders correctly (analysis/redflagdeals/final.png).
- Touch blocker still present: raising browser.c's touch session z-order from
  1 to 1000 did not change the blocked bottom-centre rectangle (x~92..627,
  y~546..720); reverted to 1. The blocker is not view 1/view 2 geometry,
  visibility, reset, or session z-order.

## Session 6 (2026-12-25/26): scroll smoothness fixes (branch single-pass)
Measured with temporary timing logs (BB10 frame/quad/ipc/ui frame/skia, removed
after verification). Drag on Wikipedia Main Page, 283 samples:
- Before: frame total median 62 ms (p90 82 ms): flush 0, paint 2, swap 1,
  did 1, send 55 = presentQuad 20 (make 3, draw 1, swap 3, post 11, back 1)
  + IPC frame-completion round trip ~35 ms.
- After: frame total median 16 ms (p90 25 ms): paint 3 (Skia paint 2 + flush 1),
  swap 1, did 1, send 10 = presentQuad 8 (make 4, draw 1, swap 3, post 0,
  back 1) + IPC 0 ms. UI frame gap median 19 ms (p90 40 ms) -> ~52-60 fps.

Fixes (all in `.cache/src/wpewebkit-dfg/` build source; AcceleratedSurface.cpp
snapshot synced to `engine/direct-rendering/`):
1. `engine/service/engine-service.cpp` keyboard_focus_script: the non-passive
   wheel listener is now attached only while `html.style.overflow === 'hidden'`
   (MutationObserver on html style attr, `syncWheel`/`observeWheel`). An
   always-on listener marked the whole page as a synchronous wheel region and
   forced every scroll event through the main thread. Verified modal redirect:
   with inline overflow hidden a synthetic wheel event is prevented and
   scrollY moves (2313->2420); with overflow cleared it is not prevented.
2. `engine/service/engine-service.cpp` fling tick uses actual elapsed time:
   `touchFlingLastTime` set at fling start, `dt = now - touchFlingLastTime`
   clamped 1..50 ms.
3. `AcceleratedSurface.cpp` `RenderTargetShareableBuffer::sync()`: skip the
   fence entirely when `usesQuadPresentation()` (QNX EGL 1.4 has KHR_fence_sync
   but no ANDROID_native_fence_sync, so exportFD fails and clientWait stalled
   the compositor every frame).
4. Frame-completion round trip removed in the quad path:
   `AcceleratedSurface::sendFrame()` calls `frameDone()` directly after
   `target->sendFrame()`; `AcceleratedBackingStore::frameDone()` returns early
   when the toplevel is BB10 and quad is enabled (new export
   `wpe_toplevel_bb10_quad_enabled()` in WPEToplevelBB10.h/.cpp). IPC send
   measured 0 ms after this.
5. `AcceleratedSurface.cpp` `presentQuad()`: removed the explicit
   `screen_post_window(buffers[0])` after `eglSwapBuffers()`. QNX Screen EGL
   posts the rendered buffer from eglSwapBuffers itself; the extra post blocked
   ~10 ms waiting for the compositor to release the buffer.
6. Cleanup: removed all temporary timing logs, `quadSetWindowPlacement`
   logging, and the periodic `logWindows()` in `engine/debugapp/native/browser.c`
   (function removed). Kept `BB10 quad: presenter ready/resized/syncQuadState`.

Final artifacts (installed on blackberry-9395, installer result::success):
- `engine/selfapp/Browser10Self.bar` md5 a49daf2cd3f3b01cd177705efdff2f7f,
  cksum 21118176 139694741.
- `main` md5 f07a5ead224e6c9933cc93c046c89642, cksum 2167381893 60152.
- `libbb10engine.so` md5 5f6b1adcb18dce289361e69276cef27d, cksum 2083429870 688064.
- `libWPEWebKit-2.0.so.1.11.7` md5 f1e6b279673b569716d37afbb2187aee,
  cksum 3618434686 103803388.
- STAGE_ID `097deb883278cd5391a80b5d62002827`.
- RAM stage marker `/dev/shmem/var/selfapp-stage.id` removed so the app
  re-staged the cleaned libs from the package; verified `/dev/shmem/var` libs
  match the package checksums and the app runs with no log errors.

Notes for future sessions:
- `install-bar.sh` scp stalled at 116 MB; use `ssh -C blackberry-9395 'cat >
  /var/rootdata/Browser10Self.bar' < bar` (~3.5 min for 139 MB) then write the
  installer job file manually (`/pps/system/installer/upd/current/job.<name>`).
- `selfapp/build.sh` packaging raced with the compile: the first .bar had the
  old `main`/`libbb10engine.so`; re-running the nativepackager step produced
  the correct .bar. Always verify .bar contents checksums after build.sh.
- Always slay all app processes (`app/native/browser`, WPEWebProcess,
  WPENetworkProcess, io.github.browser10) before pushing libs or installing a
  .bar; the icon is greyed out while any process remains.
- Remaining headroom: median frame is at the 60 Hz vsync cap; the tail (p90
  25 ms) is the GPU cost of the two-pass path (Skia FBO texture -> presenter
  quad). Next experiment (branch `single-pass`): render Skia directly to the
  Screen window surface to drop the presenter pass (~4-5 ms on the tail).

## Session 7 (2026-12-26): single-pass rendering experiment (branch single-pass)
Goal: render Skia directly into the presenter's Screen window surface (FBO 0)
and post with eglSwapBuffers, dropping the FBO texture + presenter quad pass
(~4-5 ms on the frame tail).

Implementation (all in `.cache/src/wpewebkit-dfg/`):
- `AcceleratedSurface.h`: public `usesQuadSinglePass()`; private
  `prepareQuadSinglePass(IntSize)`, `swapQuadSinglePass()`,
  `readQuadSnapshot(ShareableBitmap&)`.
- `AcceleratedSurface.cpp`:
  - `QuadPresenter` gains `sk_sp<SkSurface> skiaSurface`, `skiaWidth/Height`.
  - `bb10SinglePassEnabled()` env `BB10_SINGLE_PASS` (default on; `0` falls
    back to the two-pass path for A/B testing).
  - `usesQuadSinglePass()` = usesQuadPresentation() && m_useSkia && enabled.
  - `prepareQuadSinglePass(size)` (called from `willRenderFrame`): ensures the
    presenter exists/ready/resized, makes the current EGL context (the Skia GL
    context) current on the presenter's window surface, and wraps FBO 0 in a
    Skia surface (`SkSurfaces::WrapBackendRenderTarget`, kTopLeft origin,
    RGBA8888, stencil bits from GL).
  - `canvas()` returns the presenter's Skia canvas in single-pass.
  - `initializeColorBuffer` skips the FBO texture/Skia surface in single-pass.
  - `RenderTargetShareableBuffer::sendFrame` skips `presentQuad` in single-pass.
  - `RenderTargetSHMImage::sendFrame` in single-pass calls `swapQuadSinglePass()`
    (eglSwapBuffers on the presenter surface, then restores the Skia GL context
    to its offscreen surface) then sends the Frame IPC.
  - `RenderTargetSHMImage::readbackForSnapshot` uses `readQuadSnapshot` in
    single-pass (screen_read_window on the presenter window buffer, BGRA swizzle).
  - `destroyQuadPresenter` resets the Skia surface before destroying the EGL
    surface.
- `ThreadedCompositor.cpp`: skips `skiaGLContext()->swapBuffers()` in
  single-pass (the swap happens in sendFrame).

### White screen root cause and fix (2026-12-26)

Symptom: in single-pass the window showed only the first frame (red clear +
green probe rect); tiles/images never appeared. Solid-color Skia draws
(`clear`, `drawRect`) reached the window, image/texture draws did not.

Root cause: **stale Ganesh GL state cache after raw GL tile uploads.**
`SkiaBackingStore::Tile::update()` (CPU tile path on BB10) calls
`BitmapTexture::bindAsSurface()` (binds the tile FBO, sets the tile viewport,
binds texture 0) and `BitmapTexture::updateContents()` (raw `glBindTexture` /
`glTexSubImage2D`) on the same EGL context Ganesh uses, behind Ganesh's back.
Ganesh's `GrGLGpu` caches the bound render target (`fHWBoundRenderTargetUniqueID`),
viewport, scissor and texture-unit bindings. In the two-pass path `presentQuad()`
called `grContext->resetContext()` after its raw GL presenter draw, which
invalidated that cache every frame, so the next frame's `flushRenderTarget()`
rebound the FBO texture and viewport. Single-pass removed `presentQuad()` and
therefore the `resetContext()`, so from frame 2 on Ganesh's `flushRenderTarget()`
saw a cache hit for the presenter render target (FBO 0) and skipped
`glBindFramebuffer(0)` / `glViewport(720,720)` — the whole frame was drawn into
the last tile's FBO (720x208/256 viewport) instead of the window. The window
kept showing frame 1 (red + green probe), and the tile/image draws went into
the tile FBO and were clipped to the tile viewport.

Fix: in `SkiaBackingStore::Tile::update()`, after the raw-GL branches
(`copyFromExternalTexture` / `updateContents`), call
`PlatformDisplay::sharedDisplay().skiaGrContext()->resetContext()` (guarded by
`usedRawGL`, so the DDL/Ganesh-only branch is unaffected). This is the
single-pass equivalent of the `resetContext()` that `presentQuad()` did in
two-pass.

Also fixed: presenter Skia surface origin must be `kBottomLeft_GrSurfaceOrigin`
(the Screen window surface's FBO 0 is bottom-left; with `kTopLeft` the whole
frame was vertically flipped).

Verified on blackberry-9395 (cleaned build, no diagnostics): start page renders
correctly (Reddit / Wikipedia / Hacker News / Example tiles + address bar), app
log clean (`BB10 quad: presenter ready ...` only), no `BB10 single:` lines.

Diagnostics removed: `BB10 single:` logs and probes in `AcceleratedSurface.cpp`,
`ThreadedCompositor.cpp` (red clear + green rect probe, paint log),
`SkiaCompositingLayer.cpp`, `SkiaBackingStore.cpp` (tile branch/readback/ddl
logs), `SkiaCompositingLayerImageSetBatch.cpp` (flush probe + tile-image /
blue-raster probes), and the leftover `BB10 quad: syncQuadState` log in
`AcceleratedBackingStore.cpp`. `engine/direct-rendering/` snapshots synced
(including `SkiaCompositingLayerImageSetBatch.cpp`).

Final cleaned single-pass lib: md5 `d329bbdd0f17fadd8a31ac686805dadc`,
cksum `3088076070 103808360`.

### Frame timing (single-pass vs two-pass)

Measured with temporary `BB10 perf:` logs in `ThreadedCompositor::renderLayerTree`
(paint = paintToCurrentGLContext incl. Skia flush; send = didRenderFrame +
sendFrame incl. eglSwapBuffers + IPC), removed after measurement. Drag on a
tall local test page (20 rows of 200 px), 150 samples:
- single-pass: paint median 2 ms, send median 2 ms, total median 3 ms
  (p90 5 ms, max 7 ms).
- two-pass baseline (Session 6, Wikipedia Main Page, 283 samples): total
  median 16 ms (p90 25 ms): paint 3, swap 1, did 1, send 10 (presentQuad 8 +
  IPC 0).
The single-pass test page is simpler than Wikipedia, but the frame cost is
~5x lower and the presenter pass (make 4 + draw 1 + swap 3 + post 0 + back 1)
is gone.

### Final artifacts (installed on blackberry-9395, installer result::success)

- `engine/selfapp/Browser10Self.bar` md5 `c98943684504150983f26568ee34c9d1`,
  cksum `2512048453 139707395`.
- `main` md5 `f07a5ead224e6c9933cc93c046c89642`, cksum `2167381893 60152`.
- `libbb10engine.so` md5 `d34a56a222efe80fea4a1e9462c63ba6`,
  cksum `3561850203 689016` (engine source unchanged since Session 6; rebuilt
  binary differs only by build non-determinism).
- `libWPEWebKit-2.0.so.1.11.7` md5 `d329bbdd0f17fadd8a31ac686805dadc`,
  cksum `3088076070 103808360`.
- STAGE_ID `e04de5272c0915fa32a164a9a47921c1`.
- Installed via installer job; RAM stage marker updated to the new STAGE_ID
  and `/dev/shmem/var/libWPEWebKit-2.0.so.1` re-staged from the package
  (cksum `3088076070 103808360`). App launched from the home screen and the
  start page renders correctly.
- Installer job note: the phone shell has no `printf`; write the job with
  `echo` lines, `chown upd:upd` + `chmod 666` the file, then `mv` it into
  `/pps/system/installer/upd/current/job.<name>.bar` (first line
  `@job.<name>.bar`). A root-owned job file fails with `Permission denied`.
- `BB10_SINGLE_PASS=0` two-pass fallback was not re-tested on device (the
  selfapp launcher has no env-file mechanism); the two-pass code is unchanged
  except the harmless `resetContext()` in `SkiaBackingStore::Tile::update`.

## Session 8 — address bar special characters + overlays under the page view (2026-12-26)

User report: "I can't type special characters. Biggest bug is the menus might
appear under the page view, and few other bugs."

### Special characters / keyboard (engine-service.cpp)

- QNX Screen keyboard modifiers (`sys/keycodes.h`) are SHIFT 0x1, CTRL 0x2,
  ALT 0x4, ALTGR 0x8, CAPS_LOCK 0x10000. `wpe_modifiers_from_screen` mapped
  0x2 to CAPS_LOCK, 0x4 to CONTROL and 0x8 to ALT, so Alt/AltGr-produced
  characters reached WebKit with `altKey()`/`controlKey()` set and
  `WebEditorClientWPE::handleKeyPress` (`if (controlKey() || altKey()) return;`)
  dropped the text. Ctrl shortcuts and Caps Lock were also wrong.
- Screen `KEY_SYM` is the Unicode code point for printable keys and
  `KEYCODE_PC_KEYS` (0xF000 + PC set-1 offset) for special keys (confirmed in
  `/base/usr/photon/keyboard/blackberry_qwerty.kbd`: Return 0xF00D, LeftShift
  0xF0E1, LeftAlt 0xF0E9, SYM 0xF0D3). WPE expects X11 keysyms (0xFF00 + same
  offset for special keys, Latin-1 1:1, 0x01000000 | codepoint for other
  Unicode). Added `screen_keyval_to_wpe` (0xF0xx -> 0xFFxx, 0x08/0x09/0x0D/
  0x1B/0x7F fallbacks, Unicode > 0xFF -> 0x01000000 | cp).
- For printable keysyms without Ctrl, clear Alt/AltGr before sending to WPE so
  BB10 Alt+key alternate characters (Alt+P = '@') insert text.
- Verified via `key` API on view 1 (urlField focused): '@' with mods 0/4/8
  inserts '@', mods 2 (Ctrl) inserts nothing; '!' '#' ':' '€' with mods 4
  insert; Backspace 0xF008 deletes; Left 0xF051 moves caret; Escape 0xF01B
  cancels edit; Return 0xF00D navigates. Physical keyboard not yet re-tested
  by the user.

### Menus/overlays under the page view (AcceleratedSurface.cpp)

- The chrome view is a 720x720 presenter window at z=1; the page view is a
  separate presenter window at z=2 covering y=0..690. When the chrome opens
  the overflow menu / tabs / settings / edit overlay, `syncChrome()` hides the
  page view (`setVisible false`), but the page window stayed visible.
- ROOT CAUSE: `screen_set_window_property_iv` is a **delayed-execution**
  command on QNX Screen. `quadSetWindowPlacement` (called from
  `AcceleratedSurface::setQuadState` on `SetQuadState` IPC) set POSITION,
  ZORDER and VISIBLE without flushing. The presenter skips `eglSwapBuffers`
  while `presenter.visible` is false, so nothing else flushed the queue and
  the hide never reached the compositor. (The initial placement worked only
  because `screen_create_window_buffers`/`eglCreateWindowSurface` flush.)
- FIX: `screen_flush_context(p.screenContext, 0)` after the property sets in
  `quadSetWindowGeometry`, `quadSetWindowPlacement` and `quadApplyGroup`.
- Verified on 9395 with the clean lib: menu, tabs panel, settings and edit
  overlay all show above the page (page window `vis=0` in the window list) and
  the page window is restored (`vis=1`) when the overlay closes.
- Snapshot `engine/direct-rendering/AcceleratedSurface.cpp` synced;
  `engine/platform/bb10/WPEToplevelBB10.cpp` snapshot synced with the build
  source (added `wpe_toplevel_bb10_quad_enabled`, removed the temporary
  `toplevel set_visible` log).

### Artifacts (installed on blackberry-9395, installer result::success)

- `engine/selfapp/Browser10Self.bar` md5 `5ea4aa28d0fcd3c7f9c63dad26798afa`,
  cksum `3848541600 139706065`.
- `main` cksum `2167381893 60152` (unchanged).
- `libbb10engine.so` cksum `1587346690 689192` (keyboard fix).
- `libWPEWebKit-2.0.so.1.11.7` cksum `1278035359 103808396` (flush fix).
- STAGE_ID `af6e966f03e3e5690e2f0f2fa3bf29cd`; RAM stage re-staged from the
  package on launch (marker updated), app launched from the home screen.
- Verified on the installed build: start page renders; Alt+@ (mods 4) inserts
  '@'; overflow menu shows above the page (page window `vis=0`) and the page
  is restored (`vis=1`) on close.
- `.bar` push note: the 133 MB push exceeds the 3-minute cap; resume with
  `tail -c +<offset+1> Browser10Self.bar | ssh ... 'cat >> /var/rootdata/Browser10Self.bar'`
  and verify `cksum` before installing.

### VKB / SYM key wiring (built, not yet installed on 9395)

- Engine `send_vkb_command(mode, viewID)` now sends `V <mode> <view>` (0 hide,
  1 show, 2 show symbol picker) to UDP 8767; `on_keyboard_message` and
  `setKeyboardVisible` pass the requesting view id.
- BB10 SYM key (QNX keysym 0xF0D3) in `dispatch_key_cb` opens the symbol
  picker (`send_vkb_command(2, view->id)`) instead of being forwarded.
- `browser.c` starts a keyboard control thread on 127.0.0.1:8767 that calls
  `virtualkeyboard_change_options` + `virtualkeyboard_show/hide`, requests VKB
  BPS events, and resizes the chrome view to `720 x (720 - vkbHeight)` when
  the VKB is requested by the chrome view (restores 720x720 on hide).
- New `.bar`: md5 `a998ac833f49f22bb42ab4f746cbac7a`, cksum
  `177559207 139707177`; `main` cksum `711921015 62088`; `libbb10engine.so`
  cksum `2748176177 689388`; WPE unchanged `1278035359 103808396`; STAGE_ID
  `c2f8b6cb65cb90cd17ca44c9dac66350`. Not installed yet; phone still runs the
  previous installed build (special chars + overlay fixes).

### Greyed-out home screen icon after closing the app (2026-12-26)

User question: "Why does the app get greyed out when I close it?"

Root cause: the app never actually exits when closed. After the user closed
it, `pidin ar` still showed the app process plus `WPEWebProcess` and
`WPENetworkProcess`; the navigator rundata showed it backgrounded
(`active:false`, `covered:true`, `visible:false`, `window_state::invisible`),
not exited. Tapping the greyed icon did nothing; slaying the processes
restored the normal icon. Two causes:
- `engine/selfapp/native/bar-descriptor.xml` declares `run_when_backgrounded`,
  so BB10 lets the app keep running when backgrounded.
- `engine/debugapp/native/browser.c`'s BPS loop only handled the back key
  (`NAVIGATOR_SYSKEY_PRESS`) and ignored `NAVIGATOR_EXIT` (the event the
  navigator sends when the user closes the app; the app gets 3 seconds to
  exit). The app ignored the close request and stayed alive.

Fix: `browser.c` now handles `NAVIGATOR_EXIT` in the BPS loop: logs
`navigator exit` and calls `_exit(0)`. The WPE children exit when the IPC
connection closes (verified: slaying the app process also ends both WPE
children).

Verification on blackberry-9395 with the installed build:
- Sent `msg::terminateDname` / `dat::io.github.browser10.selfapp.testDev_r10_selfapp5387222b`
  to `/pps/system/navigator/control` (the same message the installer sends):
  the app logged `navigator exit`, all three processes exited, the navigator
  dropped the rundata, and the home screen icon returned to full color.
- SYM key via the engine API (`key` id=1 arg1=1/0 arg2=113 arg3=61651):
  engine logged `key view=1 ... val=0xf0d3`, app debug-log logged
  `vkb: show mode=2 view=1` (the VKB symbol layout request). No VKB appears
  on the Classic (built-in keyboard; BB10 docs say the VKB is not supported
  on devices with a built-in keyboard). The VKB control thread logs
  `vkb: control on 127.0.0.1:8767` at startup.

Installer gotcha: the installer sends `terminateDname` to the navigator and
waits for the reply. If the old app is still running and ignores
`NAVIGATOR_EXIT`, the navigator hangs for 120 s and the install fails with
`result::failure 500 /pps/system/navigator/control: navigator service failed`.
Slay the app before installing; after a failed attempt remove
`/pps/system/installer/upd/current/job.Browser10Self.bar` and
`/apps/.new.io.github.browser10.selfapp.testDev_r10_selfapp5387222b` before
retrying.

Final installed artifacts (installer result::success, RAM stage re-staged):
- `engine/selfapp/Browser10Self.bar` md5 `fc5a44331d87dfc19a13e1abc6179433`,
  cksum `3762426048 139707505`.
- `main` cksum `1571222235 62556` (NAVIGATOR_EXIT handling + VKB/SYM wiring).
- `libbb10engine.so` cksum `2748176177 689388` (VKB/SYM wiring).
- `libWPEWebKit-2.0.so.1.11.7` cksum `1278035359 103808396` (unchanged).
- STAGE_ID `c2f8b6cb65cb90cd17ca44c9dac66350`.

## Session 9 — example.com "Unacceptable TLS certificate" (2026-12-26)
- Cause: the app's CA bundle `engine/selfapp/support/ca-certificates.crt` was
  OpenBSD's `cert.pem` from 2021-09-30 (123 roots, newest root Dec 2019).
  example.com now serves a Cloudflare ECC chain: leaf -> Cloudflare TLS
  Issuing ECC CA 3 -> SSL.com TLS Transit ECC CA R2 -> SSL.com TLS ECC Root
  CA 2022 (cross-signed by AAA Certificate Services). Neither "SSL.com TLS
  ECC Root CA 2022" nor "AAA Certificate Services" is in the old bundle, so
  GLib/OpenSSL returns G_TLS_ERROR_BAD_CERTIFICATE and WebKit shows
  "Unacceptable TLS certificate" (ResourceErrorSoup.cpp tlsError).
  Phone clock is correct (Dec 26 2026 GMT, inside cert validity).
  `openssl verify -CAfile old-bundle` fails at depth 3 ("unable to get local
  issuer certificate"); macOS system roots verify OK.
- Fix: replaced the bundle with the current Mozilla bundle from
  https://curl.se/ca/cacert.pem (as of Dec 3 2026, 113 roots, includes
  SSL.com TLS ECC Root CA 2022). `openssl verify -CAfile new-bundle` -> OK.
  Pushed the new bundle to the phone's RAM stage
  `/dev/shmem/var/ca-certificates.crt` and the installed package copy
  `/apps/io.github.browser10.selfapp.testDev_r10_selfapp5387222b/native/etc/ssl/certs/ca-certificates.crt`
  (cksum 1667647210 189475) so the running app picks it up without a rebuild;
  the next `.bar` build will package it.

## Session 10 — stock-parity chrome rebuild + SYM picker (2026-12-26)
- Chrome rebuilt against stock BB10 browser measurements and screenshots
  (`engine/selfapp/native/chrome/index.template.html`, `build.py` now inlines
  `.svg` assets too, new assets `ic_share.svg`, `ic_open_private.svg`,
  `cs_dv_pad_lock_white.png`; generated `index.html` 157815 bytes, 35 assets
  inlined as data URIs).
- Layout (design units, 1rem = 1du; Classic 8 px/du): 80px title bar (32px
  Slate Pro title, 4px #087099->#0092CC accent line, hidden on home/new-tab),
  80px action bar (#282828, #191919 64px URL field, 2px pipe separators at
  x=94..96 and x=624..626, tabs counter inside the tab icon, 96px back /
  16px cant-go-back, 112px rightmost container with 16px margin), 96px edit
  bar (transparent full-width URL field, tabs/overflow hidden), stock start
  page grid (3x234px Classic, 2x353px 720x1280, 3x472px 1440x1440; 8px gaps,
  white tile lock badge), stock overflow menu (448px right panel, 13 items
  with icons/shortcuts/separators, bottom-anchored), stock tabs side panel
  (592px wide on Classic, full height, 86px rows, option rows Bookmarks/
  History/Private Browsing/New Tab + selected tab row, page visible on the
  right 128px), stock settings screen (6 rows, bottom back+URL bar), stock
  search/edit screen (80px search-for row, accent search text, provider
  button, suggestion row), mini bar, Sym picker overlay.
- JS: `homeVisible`/`showPage` allow `tabsOpen`/`symOpen`; `searching` class
  shows the search screen only when editing with text; `pickSym` enters edit
  mode before inserting (fixes the symbol tap being reset by `syncChrome`);
  auto-contract timer removed; delegated menu/tabs/settings handlers; debug
  hash states `#menu/#tabs/#settings/#edit/#search/#page/#editpage/#sym`.
- Headless Chrome screenshots verified at 720x720, 720x1280, 1440x1440 for
  home/menu/tabs/settings/edit/search/page/editpage/sym; no JS console errors.
- `.bar` built (139730343 bytes, cksum 3834634352) and installed on
  `blackberry-9395` (result::success); installed `chrome/index.html` 157649
  bytes, `main` 63600 bytes (cksum 2296817607), STAGE_ID
  `d8c6a2ebd575c44a2cb7fbd28ce062f7`. Latest chrome HTML (157815 bytes, cksum
  2213987871) hot-pushed to the package dir.
- Device verification (Classic, 720x720): app launched by tapping the home
  screen icon; start page renders with Slate Pro, 3-col tiles, white lock
  badges, bottom bar; SYM key (`bb10-key 0xF0D3`) opens the Sym picker over
  the start page (page visible behind it); tapping "@" inserts it into the
  URL field and switches to the search screen with the Bing suggestion.
- Hang up (End) key captured: it is a navigator syskey `NAV_SYSKEY_END` (1),
  not a keyboard keysym. `bb10-key 0xF057` (`KEYCODE_END`) does not trigger
  it. `slog2info -W` while pressing shows `navigator ...
  apphandler_handleSystemKey`, `phone ... syskey event received with key:
  1-[NAV_SYSKEY_END]`, `csuifw ... NavigatorMessageConverter::cascades got
  system key from navigator dat=End`. Injected swipes up from the bottom
  bezel do not trigger the home gesture (they scroll the foreground app).
  Documented in the bb10-devices and bb10-ux skills.
