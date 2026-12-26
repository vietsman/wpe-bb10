# Decisions (append-only)

- 2026-12-23: Brochure UI is HTML/CSS/JS chrome rendered by WPE WebKit; native shell only owns Screen app window/group, engine spawn/env, VKB, single-instance lock.
- 2026-12-23: Shared-memory presentation is the only tested working mode (`BB10_NO_DIRECT=1`); direct rendering opt-in and crash-prone.
- 2026-12-23: Never `kill -9` mid-load or kill name-matched engines; only SIGTERM processes under Brochure package path. Root only for test tools, never reboot/remount/kill system services.
- 2026-12-23: On second launch while instance alive, new process takes over (SIGTERM old shell, wait lock, start new) rather than exit silently. Reason: icon tap while a background/hidden instance held lock exited without a window, making app look like it never launches. Old shell waits for engine child exit before releasing lock so new engine can bind 8785.
- 2026-12-23: WPE runtime source is overridable via `WPE_RUNTIME=<dir> ./build.sh`; current deployed build uses `brochure/runtime/wpe-current`.
- 2026-12-23: Avoid other phones (bb10wireless = user daily, bb10webkit flaky/down); test device for this fork is blackberry-976e (192.168.0.82).
- 2026-12-23: Preserved kernel ring buffer (`/var/log/kringbuffer_reset_preserved.tmp`) is the key reset evidence; copy it off the phone before anything else after a reset. The `slogger*_reset_persisted.tmp.<time>` files are from the short reset-cause boot, not pre-reset logs (quip disabled).
- 2026-12-23: Further phone crash tests are extremely limited (user directive). Before any heavy-page load, implement and verify (safe launch only) a RAM-only runtime: stage engine runtime, fonts, graphics libs, system libs and WPE caches/logs in /dev/shmem (=/tmp), inheriting prior engine-project mitigations. One controlled heavy-page test after that.
- 2026-12-23: ICU_DATA must point at a directory containing icudt76l.dat directly; app package changed to copy file to share/icu (matches push-wpe.sh).
- 2026-12-23: App test harness uses /tmp/bb10-debug-BB10_PRESENT_QUAD and /tmp/bb10-debug-BB10_QUAD_STAGE file toggles (trailing newline trimmed), script uses view html /apps/.../native/round.html because data: URIs in view load never spawned WebProcess.
- 2026-12-23: BB10_PRESENT_QUAD=0 must mean off (bb10QuadEnabled compares "0"); earlier newline made "0\n" truthy.
- 2026-12-23 (host): No pixel-perfect method: the chrome must be dynamic and usable on other BB10 devices. Sizes are in BlackBerry 10 design units (1rem = 1du set from display px-per-du: 8 Classic, 9 Q10, 10 Z10, 12 Passport, 6 at 540x960; du derived in shell from screen SIZE + PHYSICAL_SIZE via ~0.693 mm/du and passed as query param). Shell window/geometry uses actual panel size (not 720x720). Start grid/panels use CSS grid/min()/vw, not fixed 720 px coordinates.
- 2026-12-23 (host): /tmp on blackberry-976e is a root-owned (755) eMMC directory, not the RAM shared-memory path; app uid cannot create there. RAM staging is in /dev/shmem/brochure-runtime. QNX /dev/shmem quirk: a newly mkdir'd empty directory can't be stat'ed/traversed until a regular file exists inside it; staging creates a `.keep` in each dir and we avoid shell mkdir -p / rm -rf. Also /bin/sh staging was replaced by in-process C mkdir/opendir/fopen/readlink copy because the app sandbox can't rely on fork/exec of /bin/sh (or failed for other reasons).
- 2026-12-24: Do not touch engine code; finish chrome first. Crash mitigation is shell-only flat RAM staging in existing /dev/shmem/var (+ /dev/shmem/var/tmp for GIO module): copy engine binary, WPE child executables, injected bundle, ICU data, ca bundle, GIO module and all engine libs (under SONAME) per STAGE_ID; fonts/graphics/caches remain packaged paths for now. Triggered only on launch/STAGE_ID change; if staged engine fails health the shell falls back to packaged runtime. Known extra duplicate `libWPEWebKit-2.0.so` (installed package has unversioned copy) wastes ~100MB; can be skipped later (copy only versioned .so.* names) if memory matters.

- 2026-12-24: Match stock BB10 content WebView density using WebKit-BB10 source rule (deviceDPI=round(avg PPI), DPR=deviceDPI/160): Classic 720x720@62mm => 391x391 logical screen, 390x374 CSS content viewport. Use WPE scale 1.846153846 in the rounding window so trunc(logical*scale) is exact physical 720x690; keep API/Screen geometry physical and convert at WPE view/touch/quad-presenter boundaries.
- 2026-12-24: Do NOT change WebKit clear path or force WebKitWebView opaque white background from engine: experiments caused initial content blank/white until scroll. Fix transparent initial canvas in the quad presenter fragment shader by compositing premultiplied texture over white (matches stock opaque-white WebView background) while leaving WebKit compositor untouched.

- 2026-12-24: Reverted stock-DPR scaling experiment completely to known-good binaries after black render holes/flicker/touch regressions; keep 720x690 viewport. Do not retry DPR scaling without fixing Skia target clearing/background and proving physical touch.

- 2026-12-24: Final approach after regressions: keep known-good touch/quad pipeline; change viewport with per-view page zoom only (1.84375), full 720 height (no bar), and fix Skia background by clearing to white every frame. Do not re-apply platform DPR scale.

## Session 2 (2026-12-24)
- Keep opaque white WebView background + alpha-over-white presenter shader to prevent black transparent regions.
- On QNX/Adreno 225 use CPU layer-tile rasterization and disable DDL; GPU tile paths (DDL and non-DDL) caused black/corrupt tiles.
- Keep full-target clear + repaint per Skia composition (when clearColor set) for clean swap-chain targets; accept cost.
- Add 1px idle resize nudge at load finished to rebuild stale layers after navigation.
- Directtouch: UIProcess-synthesized scroll (Began/Changed/Ended) + fling + pointer click; bypasses DOM touch listeners/pinch (documented limitation).
- Script polling disabled unless BB10_ENABLE_TEST_SCRIPT; never poll eMMC during touch.
- Previous "always-white clear alone fixed black" claim retracted; previous DPR/scaling experiment remains reverted.

## Session 3
- Hybrid touch: forward DOM TouchEvents for every touch while keeping immediate UI-process single-finger scroll/fling/tap; disable WPE gesture controller in direct touch mode.
- Multi-touch pinch uses webkit_web_view_set_magnification(); long-press selects word via JS caretRangeFromPoint.
- Modal overlays: force html overflow-y auto and redirect wheel events to document when inline html overflow hidden is set.
- QNX child launch uses posix_spawn with direct client fd, CLOEXEC on other fds, app startup barrier; selfapp stage reuse trusts RAM marker/existence.

## Session 4
- Keep full-target Skia clear/repaint after damage-only paint produced all-white frames on swap-chain targets.
- Pace direct-quad presentation ~60 Hz and glFinish before screen_post_window.
- Use 2 CPU tile painting workers on QNX and event-time timestamps for touch velocity/fling.

## Session 4 remediation
- Roll back the entire Session 4 smoothness pass: glFinish + 60Hz sleep pacing stalled Adreno presentation; 2 CPU tile workers contended on the dual-core Classic. Keep Session 3 known-good binaries and full-target clear. Any future performance work must be measured behind isolated flags before deployment.

## Session 6
- Keep the quad presenter path; remove the redundant screen_post_window after eglSwapBuffers (QNX EGL posts from swap) and the frame-completion IPC round trip in the quad path.
- Conditional non-passive wheel listener only while html.style.overflow==='hidden' (always-on forced synchronous wheel handling).
- Next experiment on branch `single-pass`: render Skia directly to the Screen window surface to drop the FBO->presenter pass.
