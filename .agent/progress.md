# Progress

## Goal
Port WPE WebKit 2.54 to BB10 (Classic) with multi-process kept; current acceptance target is criterion 3: frames reach the panel with no glReadPixels and no CPU copy. Test phone: blackberry-9395 (192.168.0.91, ssh alias blackberry-9395). PROGRESS.md at repo root is authoritative for detailed log.

## Status
- Fresh runtime deployed to blackberry-9395 at /accounts/1000/shared/misc/bb10-wpe including required libEGL.so.2/libGLESv2.so.1 shim symlinks in $D/lib.
- App package Browser10Self.bar rebuilt and installed (package io.github.browser10.selfapp.testDev_r10_selfapp5387222b); appdata under /accounts/1000/appdata/io.github.browser10.selfapp.testDev_r10_selfapp5387222b.
- Found and fixed app WebProcess SIGABRT root cause: app packaged ICU data in share/icu/76.1/ while ICU_DATA expects icudt76l.dat directly in share/icu. Confirmed one-variable in shell engine (same lib, only ICU_DATA=app layout aborted). build.sh now copies icudt76l.dat directly; package verified.
- Live toggles in selfapp main.cpp: /tmp/bb10-debug-BB10_PRESENT_QUAD (newline stripped; "0" = off) and /tmp/bb10-debug-BB10_QUAD_STAGE. WebProcess startup diagnostics + fatal signal handler (pc/lr dladdr + stack dump) in AuxiliaryProcessMain.h and AcceleratedSurface.cpp; spawn fd/fork diagnostics in ProcessLauncherGLib.cpp.
- App 10-launch quad-OFF baseline: 10/10 fatal=0, load=1, renders=1-2, no spawn errors (lib md5 f258cfb7 era).
- presentQuad stages rewritten exactly: 1=create window/buffers/EGL surface; 2=+makeCurrent+restore; 3=+draw+restore; 4=+swap+restore; 5=+screen_post_window+restore, logging glGetError/eglGetError/swap/post rc. lib md5 4014102bc58f0e60b5c44303b63be96d; app installed with this lib.
- Currently running in background: 5 stages x 10 app launches each via launcher PPS msg::start, script view create + view html round.html + destroy, results in /tmp/app-stage-results.txt on phone (ssh sh_2a57d8bda001zWdUKaodvI8CpZ).
- Earlier intermittent issue: fork() in app ProcessLauncherGLib returned -1/EBADF once (g_error -> fatal signal 5 in UI process); later app launches forked fine (diagnostics still in place). Keep on watch.

## Next steps
1. Read /tmp/app-stage-results.txt when background job finishes; record per-stage results in PROGRESS.md.
2. If a stage crashes, fix first crashing stage (one change per test) with before/after evidence.
3. Prove presentation with alternating colors page in app, two panel captures showing different colors in child window.
4. Only after that remove glReadPixels/UI-side copy for quad path (keep IPC frame-done/buffer release), verify no readback in logs, 5 min scroll/animate.
5. Deploy matching lib md5s to shell runtime and (if reachable) second phone; record md5s.

## Open questions
- Any remaining quad-stage crash in app context.
- Why one app fork() returned EBADF intermittently (reproduce with spawn diagnostics if recurs).
- Panel captures need app foregrounded/unlocked; launcher PPS start gives background fullscreen::0; may need icon tap or user touch.
- 2026-12-24: Foreground quad presentation works: post rc=0 errno=0; background
  (launcher PPS start) gives EBUSY. Panel alternating colors proven earlier
  with SHM active (red/green/blue). No-readback + no UI copy implemented:
  solid magenta confirmed by user on phone (quad window visible/direct);
  texture mode black because presentQuad ran outside Skia context; now reverted
  to Skia context config/context for window surface (lib eba76ea8). Next: install
  package on 9395, launch foreground via unlock+icon, capture colors with no
  readback/no UI copy; then 5-min animation test; sync lib to shell runtime and
  both phones if reachable.
- 2026-12-24: CRITERION 3 reached (user confirmed app foreground flashing with
  lib 7f8b959): no glReadPixels, no UI CPU copy/post; quad child window posts
  directly; texture fix was unbinding GL_ARRAY_BUFFER before client-side
  glVertexAttribPointer (Skia buffer was bound). Pending: verify logs/captures,
  5-minute animation/scroll run, deploy shell runtime lib 7f8b959.
- 2026-12-24: 5-minute soak passed: +444 post rc=0 frames (537 total), 0 fatal,
  0 bitmap dumps, 0 UI render/post; app/WPE alive. Criterion 3 PASS. Final
  cleanup: sync lib 7f8b959 to shell runtime, update records.
- 2026-12-24: DONE. Criterion 3 PASS (user confirmed flashing; 5-min soak +444 rc=0 posts, 0 fatal/bitmap/UI post). Final lib 7f8b959 in app and shell runtime ($D/lib cksum verified); bar md5 f191d388254ef6ea3fa96712b90c636e. Sources snapshotted in .agent/engine-src.
- 2026-12-24: Repo sync: tracked engine/platform/bb10/WPEToplevelBB10.cpp updated; final WPE sources copied to engine/direct-rendering/; docs (STATE/HUMAN/ENGINE-REQUIREMENTS/DIRECT-RENDERING-OPTIONS/fallback README/PROGRESS) updated; selfapp/build.sh aligned with final alternating-color script. Committing all pending work on branch direct-rendering.
- 2026-12-24: Next-phase prep done: debug scaffolding removed; quad default on; per-view presenter with UI IPC geometry/visibility/zorder/group + resize/teardown; verified single view and multi-view create/resize/hide/show/destroy on blackberry-9395 (lib md5 c405bb7b27a67f10986de553c36e223d). Docs/source snapshots updated; committing and pushing next.
