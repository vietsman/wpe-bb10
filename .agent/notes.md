# Notes

## Key paths
- Brochure repo: `/Users/alex/Documents/Browser10/brochure/`
  - `native/shell.c` - native shell; lock takeover in `acquireSingleInstanceLock`/`onSignal`.
  - `assets/chrome/index.html` - single-file chrome HTML/CSS/JS (script at end of body).
  - `stage-engine.sh` - copies `../engine/service/engine-service.cpp` snapshot, builds `bb10-engine` in docker `bb10-wpe-build`, stages runtime from `WPE_RUNTIME` (default `runtime/wpe`, currently tests use `runtime/wpe-current`).
  - `build.sh` -> `build/Brochure.bar`; builds NDK via docker `yamsergey/bb10-ndk:0.6`.
  - `scripts/deploy.sh [host]` - SIGTERM package processes then installer PPS job; `scripts/forensics.sh [host]` writes `build/forensics-HHMMSS/evidence.txt`; `scripts/memwatch.sh`.
  - `build/forensics-171344/evidence.txt` - latest reset evidence.
- Runtime snapshots: `brochure/runtime/wpe/` (verified 2026-12-22, lib md5 f4f691a0...), `brochure/runtime/wpe-current/` (14:59 build lib md5 cde5ae7f7faa7270429db4b63f62bbf6).
- Shared engine tree (owned by other conversation; read-only): `/Users/alex/Documents/Browser10/engine/`. Newest lib at `.cache/build/wpe-dfg/lib/libWPEWebKit-2.0.so.1.11.7` md5 f3c4f9a5978049cebc866e57df662fca (17:05). Engine service source `engine/service/engine-service.cpp` (grep for "inprocess-ui" is in WPE library build, not service source).

## Phone: blackberry-976e (192.168.0.82, BB10 Classic SQC100-4)
- SSH alias `blackberry-976e`, root via `~/.ssh/id_rsa4x` (ssh config handles ssh-rsa).
- Phone shell limited: `export PATH=/proc/boot:$PATH`; no head/tr/strings/ps/timeout/md5sum/tail? tail exists; use `pidin ar`, `sed`, `awk`, `grep`. Huge IDs (e.g. 32264405) are PIDs.
- Screen locks after ~10 s (`backlightTimeoutSeconds:n:10`). Between tool calls it locks; do unlock+action in ONE ssh command: `/tmp/bb10-display-on >/dev/null; /tmp/bb10-swipe 360 650 360 200` (unlock), then actions within <10 s or touch periodically.
- Lock screen shows big clock + bell + camera; home screen "empty page" has wallpaper+date+dock; swipe left `650 400 -> 100 400` goes to icon page (Brochure icon center ~503,455). Home dock home icon at (299,665).
- Tools after reboot are gone from /tmp; copy `engine/build/bb10-swipe`, `engine/build/bb10-screenshot`, `engine/tools/bb10-display-on` to phone `/tmp`, chmod 755, `/proc/boot/pathtrust /tmp/<tool>`. `bb10-swipe x y x y` acts as tap. Engine tools also include `engine/build/bb10-key`.
- App package paths: installed native under `/apps/ca.brewberry.brochure.testRel_ry_brochure3751d0e_/native/engine/...`; app data `/accounts/1000/appdata/ca.brewberry.brochure.testRel_ry_brochure3751d0e_/data/` (`shell.log`, `engine.log`, `brochure.lock`, `fonts.conf`).
- Package process: `pidin ar | awk '$2 ~ /^ca.brewberry.brochure/ {print $1}'`; engine child path contains package id and `bb10-engine`, children `WPEWebProcess`, `WPENetworkProcess`.
- Icon launch from home while unlocked starts app foreground (`fullscreen::<pid>`). Launcher PPS `msg::start` starts in background (`fullscreen::0`), docs in `docs/navigate-control-screenshot.md`.
- To get home from a foreground app, killing its pid returns to home; tap home icon (299,665) inside app does not work. Avoid `kill -TERM 0` (kills own ssh shell process group!). Settings app can interfere.
- Engine API debugging: `ssh -f -N -L 18785:127.0.0.1:8785 blackberry-976e`, then `curl 'http://127.0.0.1:18785/state?token=brochure'`; `/call` with `method=loadURL&id=2&arg1=<urlencoded>&token=brochure`, `method=getState&id=2`. Chrome view id=1, page view id=2 (720x571, y=75).
- Screenshot: `/tmp/bb10-screenshot /accounts/1000/shared/camera/x.ppm` then scp back + `magick x.ppm x.png`; allow ~1 s before reading (race gave truncated file once).

## Reset findings
- Reset 13 at 23:10:48 GMT Dec 23 2026 on blackberry-976e after loading Wikipedia in Brochure (launched ~22:48? Actually reset occurred ~23:10 during/after load; user said phone rebooted).
- Reset cause: `0x00000100 kernel`, `HW_RESET_AP_WD`, PMIC 0x0405938d, `Reset Initiator = procnto-smp-instr`, reason none; reset_cause logs "kernel panic/watchdog reset detected, save logs and initiate hard reset" and "quip is disabled, won't save logs" -> no preserved logs. `watchdog_bark: 0`, `watchdog_flag: b2c6a98e`, `hwfault_type: 0`.
- engine.log last lines before reset only show normal `WPEToplevelBB10: render_buffer 200 ...`; no WPE crash/abort message. engine.log showed "inprocess-ui: sending CreateWebPage id=17" amid touches (likely chrome createPage retry or second page creation; note chrome JS polls?).
- `memwatch.log` did not exist after reset; `sh memwatch.sh 300 &` via ssh did not survive or failed.
- Loading example.com succeeds (progress 1.0) and displays "Unacceptable TLS certificate" error page; phone stayed up. Loading Wikipedia triggers reset. So not all pages.
- Note phone clocks: phone date shows GMT in logs; host CST = GMT-6.

## Build/deploy
- Build with runtime selection: `cd brochure && WPE_RUNTIME="$PWD/runtime/wpe-current" ./build.sh > build/build.log 2>&1`; version bumps 0.1.0.x.
- Deploy: `./scripts/deploy.sh blackberry-976e` -> prints `result::success`; installer job deletes job file itself; verify `/apps` and appdata.
- After install/deploy phone may lock; unlock within one ssh command.

## Kernel crash evidence 23:10:48 GMT reset
- `/var/log/kringbuffer_reset_preserved.tmp` copied to `brochure/build/forensics-2310/kringbuffer_reset_preserved.tmp` (3877 bytes, 59 lines).
- Shutdown[1,1] S/C/F=5/4/3 C/D=fe1513f4/fe1f6edc state(1000f00)= now lock exit specret; instruction[fe17609c] (vm_pageio@301); last_fsr: 0:80000807 1:00000007.
- Fault thread PID-TID=32296962-1 = WPENetworkProcess (per pre-reset pidin: engine 32280657, WPENetworkProcess 32296962, WPEWebProcess 32301099, shell 32264405).
- Active aspace PID=741404 "proc/boot/devb-sdmmc-rim-msmsdcc" (eMMC driver).
- regs: r0=8282dca0 r1=0x12 r2=0x16 r3=2 r4=8282dca0 r5=0x12 r6=2 r7=0x12 r8=0xd r9=904f4e00 r10=904f4e2c r11=0xd r12=904f4e30 sp=8ffbccc8 lr=fe17df24 pc=fe17609c cpsr=8000001f.
- `/var/log/` also has: WPEWebProcess.core (Dec 23 16:57), sshd.core (23:17), slogger*_reset_persisted.tmp.2026-12-23_{19-22-18,22-34-55,23-10-49}, kringbuffer_reset_preserved.tmp, srp.tmp.*, boot/slog.zip.
- `reset_cause` boot at 23:10:46-49 logged Reset 13 kernel then hard reset; final boot 23:10:55.
- memwatch works when run in foreground/persistent; background via `nohup &` dies on ssh close (no process in pidin after). memwatch.log written to /accounts/1000/shared/camera/memwatch.log; script must be executable? chmod 755; running `sh script` worked in foreground.
- At idle 23:18: MemTotal 2097152 kB, MemFree 1219972 kB; engine map_size 97.9MB phys 7.4MB; network 86MB/0; web 149.7MB/15.5MB.

## Crash #3 (00:10 UTC Dec 24) local page reproducer
- Host HTTP server: `python3 -m http.server 8123 --bind 0.0.0.0` in `/tmp/brochure-www`; host IP 192.168.0.100 (port 8080 busy by other Python pid 1615; don't kill).
- `/tmp/brochure-www/t1.html` (tiny HTML) loaded in Brochure view 2 OK: title "Local T1", progress 1.0000, phone alive; screen capture showed page text at top but bottom half shown as noise stripes (note visual glitch, investigate later).
- `/tmp/brochure-www/wiki.html` = host-curl `/tmp/wiki.html` (448 KB original) with scripts/link removed, img src rewritten to `http://192.168.0.100:8123/dot.gif`, size 363 KB, 243 divs, 16 imgs. Server log shows both wiki.html and dot.gif GETs from 192.168.0.82. Phone reset within 8 s.
- kringbuffer_3.tmp: same Shutdown[1,1] S/C/F=5/4/3, vm_pageio@301, r0=827a48e0 r1=0x12; fault thread [0]PID-TID=21336146-1 = WPEWebProcess; [1] kernel thread 1-11 aspace devb-sdmmc.
- Decoded crash: ARM code at fe176070 in vm_pageio: reads bytes at r0: valid if (b0==4 && b2==0) || b0==5 else `udf #0xfffd` (line 301) panic; then requires b3 & 2 else panic line 302; requires (r1 & ~0x7f)==0 else panic (r1=0x12 passes). r0 object state likely invalid. So kernel *deliberate assertion* inside QNX kernel vm_pageio paging path, not raw external fault.
- Dump #3 stack ASCII strings: `/base/usr/lib/python3.2/lib-dynload/_posixsubprocess.so`, `/base/bin/chemod`, `/base/usr/bin/which`, `base/usr/sbin/coreServices2`, `/base/lib/dll/csauthorization.so`; dump #2 had `/base/usr/lib/qt4/lib/libQtSql.so.4.8.6`. These look like recent path arguments on kernel stack; not necessarily app files.
- Host curl Wikipedia with browser UA worked: 448522 bytes, http 200. Stock browser got Wikimedia bot-error page (01f0bde).
- Removing external CSS and scripts did NOT prevent reset for local wiki.html.

## Root cause research: same kernel fault already investigated by engine project
- `engine/docs/INCIDENT-2026-12-13.md`, `INCIDENT-2026-12-14.md`, `OPTIMIZATION.md` document the identical kernel reset (`vm_pageio@301`, Reset Cause 0x100 kernel) on bb10wireless/bb10webkit/other devices with Browser 2026 / WPE.
- Dec 14 incident kringbuffer (`analysis/incidents/2026-12-14-wireless/kringbuffer_reset_preserved.tmp`) has identical registers at fault: r1=0x12, r2=0x16, r3=2, r4=r0, lr=fe17df24, pc=fe17609c; CPU0 thread was io-pkt-v6-hc, CPU1 aspace WPEWebProcess launched from `/dev/shmem/browser2026-engine` (RAM-staged runtime). So RAM-staging WPE alone does not fully prevent it; blame eMMC/kernel page I/O or memory pressure interaction.
- Engine project mitigations: single shared WebProcess (forced BB10_WEBKIT_SINGLE_PROCESS=1 in engine-service.cpp), serialized navigations, 3-view cap, low-memory guard (<128MB free), WebKitMemoryPressureSettings(512MB, .45/.6, 5s poll), runtime copy to /dev/shmem in Browser2026 wrapper, strip (not mapped at runtime).
- Our Brochure build lacks: RAM staging, moving WPE caches/logs/fonts/graphics off eMMC. It uses runtime from `/apps/.../native/engine` on `/dev/emmc/user0` qnx6; ICU + lib mapped from eMMC; WPE network cache `.cache/wpe/WebKitCache`, HSTS sqlite, fontconfig cache and engine.log are on appdata eMMC.
- `/proc/<pid>/mappings` per page gives object_name; at idle WebProcess (150MB map) has libWPEWebKit 15,644 pages (9,870 nonresident), ICU 7,777 pages (7,668 nonresident), `**unlinked**` 8,069 pages mostly resident (probably shm/JIT), heap 6,603, fonts cour.ttf/SlatePro.ttf mapped, sc-a2xx.so etc.
- `/tmp` is symlink to `/dev/shmem` (RAM, 777). `/base/bin/cp`, `/base/bin/rm`, `/base/bin/ln`, `/bin/sh` (ksh) exist. `cp -RL` works and dereferences symlinks; graphics dir symlinks are absolute /base so need -RL. Fonts repo is 177 files, 84,243,463 bytes (80.3MB). Graphics dir 4.4MB. Runtime stage 141MB. App can write /dev/shmem (slogger2 files there).
- Engine env from `pidin -p W env`: HOME=appdata/data, GRAPHICS_ROOT=/base/usr/lib/graphics/msm8960, ADRENO=A225, LD_LIBRARY_PATH has home/.bb10lib, app engine/lib, /base/usr/lib, /lib, BB10_NO_DIRECT=1, BB10_WEBKIT_SINGLE_PROCESS=1, BB10_ENGINE_AUTO_RESTART=0, SANDBOX=appdata.
- `pidin -p` also shows app threads; `.bb10lib` symlinks point libEGL.so.2/libGLESv2.so.2 -> /base .so.1.
- WPE identity via `pidin -p <pid> env`; per-cell mappings format header: mi_vaddr,...,mi_paddr (ffffffffffffffff = nonresident in PTE), object_name (last col). `summary` script in brochure/scripts/summarize-proc.sh.

## blackberry-9395 / current WPE criterion-3 session
- Host key: ssh blackberry-9395 (192.168.0.91). PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin:/base/bin.
- Phone lacks head/printf/tr/md5sum; use sed/awk/grep/pidin. Kill app instances: pidin ar | grep -F browser10.selfapp.
- Launch app via launcher PPS: { echo "msg::start"; echo "dat::io.github.browser10.selfapp.testDev_r10_selfapp5387222b,ORIENTATION=0"; echo "id::x"; } | /base/usr/bin/ppsreq /pps/services/launcher/control?wait. This is background (fullscreen::0).
- Runtime: D=/accounts/1000/shared/misc/bb10-wpe; libWPEWebKit at $D/lib/libWPEWebKit-2.0.so.1.11.7; must keep $D/lib/libEGL.so.2 -> /base/usr/lib/libEGL.so.1 and libGLESv2.so.2 -> /base/usr/lib/libGLESv2.so.1.
- App logs: /accounts/1000/appdata/io.github.browser10.selfapp.testDev_r10_selfapp5387222b/logs/log (UI stderr), data/web-stderr.txt (WebProcess), data/web-stderr.txt.network, data/debug-log.txt. App package path /apps/<pkg>/native.
- Fast repackage: modify engine/selfapp/stage/native/* then docker exec bb10-wpe-dev ... blackberry-nativepackager; full build selfapp/build.sh also compiles engine service (~5 min).
- Screenshot tool: /tmp/bb10-screenshot (after scp build/bb10-screenshot, pathtrust), /tmp/bb10-display-on on, /tmp/bb10-swipe, /tmp/bb10-key. Home screen icon Browser10 Self at ~ (636,305) after swiping left; lock screen unlock swipe 360 700 -> 360 150.
- Shell engine: copy $D/bb10-engine /tmp/bb10-engine + pathtrust; env same as PROGRESS; API via ssh -f -N -L localport:127.0.0.1:8765 blackberry-9395 (be careful stale tunnels; use fresh port like 18901 and kill by lsof/ps).

## Staged-RAM build 0.1.0.118 (18:40 host / 00:40 GMT)
- Backed up previous working bar to /tmp/Brochure.116.bar and shell.c to /tmp/shell.c.bak.
- Modified `brochure/native/shell.c`:
  - added `runShellCommand` (fork `/bin/sh -c`), `readTrimmedFile`, `writeFontConfigAt(confPath,fontRoot,cacheDir)`, and `prepareRuntime()`.
  - `prepareRuntime()` stages into `/tmp/brochure-runtime` (= /dev/shmem): `engine` dir from app package, `/base/usr/fonts/font_repository` via `cp -RL`, `/base/usr/lib/graphics/msm8960` via `cp -RL`, syslib copies (libiconv, libscreen, libbps, libexpat, libintl, libEGL.so.1, libGLESv2.so.1, /base/lib/libproxyinfo.so.1) plus symlinks libEGL.so.2/libGLESv2.so.2, dirs home/.cache, home/.local/share, home/.config, tmp, fonts, syslib, fontconfig-cache. Uses STAGE_ID marker to reuse; writes /tmp/brochure-runtime/fonts.conf with shmem font dirs/cache.
  - `startEngine()` when stageReady: LD_LIBRARY_PATH=runtime/syslib:runtime/engine/lib:/base/usr/lib:/lib; GIO_EXTRA_MODULES/SSL_CERT_FILE/WEBKIT_EXEC_PATH/WEBKIT_INJECTED_BUNDLE_PATH/ICU_DATA under runtime/engine; HOME=runtime/home; TMPDIR=runtime/tmp; XDG_CACHE_HOME/DATA_HOME/CONFIG_HOME under runtime/home; GRAPHICS_ROOT=runtime/graphics; ADRENO=A225; enginePath=runtime/engine/bb10-engine; engine.log=runtime/engine.log (RAM). Fallback to original eMMC env if staging fails.
  - main calls prepareRuntime() just before startEngine() (after screen window posted/BPS init). Removed early writeFontConfig.
  - `stage-engine.sh` writes `stage/native/engine/STAGE_ID` = `date +%s`.
- Built with `WPE_RUNTIME="$PWD/runtime/wpe-current" ./build.sh` -> `build/Brochure.bar`, version **0.1.0.118**, 133MB, build log `build/build-staged.log`.
- Deploy to blackberry-976e running via scripts/deploy.sh (background; 133MB scp + installer can take minutes).
- Verification plan (safe launch only): check shell.log for `staging runtime` + `runtime stage ready=1` + engine started path `/tmp/brochure-runtime/engine/bb10-engine`; pidin children paths under `/tmp/brochure-runtime/engine/...`; mappings of all brochure pids show libWPEWebKit/ICU/fonts/graphics/syslibs from `/dev/shmem/brochure-runtime/...` and no `/accounts` cache writes; chrome screenshot renders; then safe local t1.html; only then one heavy local wiki_plain.html test.
- Watch out: `cp -RL` fonts may take few seconds; stage copy ~225MB total at first launch; `/dev/shmem` RAM; per-launch stage reuse by STAGE_ID.
- Host 2026-12-24 ~01:30 GMT: .120 staging initially failed `stage: mkdir failed` with `/tmp/brochure-runtime` and `/dev/shmem/brochure-runtime`. Root causes: (1) `/tmp` is root-owned 755 on this image, app uid cannot create; (2) QNX `/dev/shmem` empty directories created by `mkdir -p` are not stat-able/traversable until a file exists; add `.keep` files or real content; (3) in-process C recursive copy replaces `/bin/sh -c cp/mkdir/rm` to avoid shell dependency.
- Dynamic chrome update: CSS px converted wholesale to rem where 1rem = 1 design unit (px/8 from Classic reference), root font-size set by inline head script from `du` query param (window.__brochureDu). Shell queries `SCREEN_PROPERTY_DISPLAY_COUNT/DISPLAYS/SIZE/PHYSICAL_SIZE` with APPLICATION context, computes du = round(width*0.693/physicalWidthMm), passes `w,h,du` in chrome base URL and sizes chrome view 0,0,screenWidth,screenHeight via setGeometry arg1..arg4. Chrome barHeight uses du: 10du bar / 3.75du mini-bar. Start grid is CSS grid minmax(24rem,1fr) square tiles; tabs panel min(74rem,84vw); overflow menu min(56rem,84vw).
- Staging path switched to `/dev/shmem/brochure-stage` (fresh) because earlier root manual tests left `/dev/shmem/brochure-runtime` entries that path lookup could not remove (mv/rm failed "Source file not found"); those stale entries are harmless until reboot. Build 0.1.0.125 (bar 19:35) includes in-process C staging + dynamic screen/du + dynamic rem chrome. `display 720x720 du=8` confirmed in shell.log. Awaiting deploy/launch to verify stage copies into /dev/shmem/brochure-stage and stageReady=1.
- 2026-12-24 02:40 GMT: Flat RAM staging verified on blackberry-976e, installed build 0.1.0.129 (bar build-flat2.log). shell.log: `runtime stage ready=1`, `engine started ... path=/dev/shmem/var/brochure-engine stage=1`; pidin shows engine + WPENetworkProcess + WPEWebProcess running from /dev/shmem/var. Relaunch reuses stage instantly (`runtime stage ready=1` without restaging). Mappings use /dev/shmem/var libs. Chrome renders dynamically (du detection 720x720 du=8; start grid exactly 3x234 px with 9 px gaps on Classic because rem units compute to same stock values while scaling elsewhere). Verified screens: start page, tabs panel (selected tab #0092CC + close X + New Tab), right overflow drawer (Settings/Forward disabled/Reload), Settings screen + provider switch to Google persisted, edit overlay + provider dropdown (Google checked), page navigation error page (Reddit/HN DNS failure, safe) with full action bar then 3s mini-bar 30px with cert icon and URL; reload/error page white fills above bar. No kernel reset after many safe launches/tests; MemFree ~917 MB with stage loaded (~480MB /dev/shmem/var). Note: root bb10-swipe tap injection sometimes fails if taps are too close or screen locked; use >=2s spacing and unlock first; this is test tooling only. Temporary debug JS probes (#probe/evp/evlist) were removed from the running DOM via executeJavaScript; clean fresh app pid 79085729 running start page.
- Final chrome verification on clean fresh app (0.1.0.129, flat stage): start page (4 tiles, bottom bar, overflow dots), tabs panel, overflow drawer, Settings + Google provider switch (persisted to edit overlay badge), edit overlay + provider dropdown list (clean screenshot /tmp/prov2.png equivalent on device), URL field tap focuses (blue outline/outline + cancel button), real tap URL opened edit overlay after spaced injection; page navigation to DNS-error page shows full bar then contracts to 30px mini-bar with cert icon + URL text after 3s. Dynamic rem layout: `1rem = 1du` set from shell display/du query; Classic 720x720 du=8 yields same 234px tiles/80px bar while Q10/Z10/Passport scale. No engine changes; no kernel reset during all safe tests. Host temp tunnels killed.
- Final criterion-3 lib md5 7f8b959399bad7609f948958cbaf90ec; bar md5 f191d388254ef6ea3fa96712b90c636e; source snapshots .agent/engine-src.
- Root screenshot tool can return black for the direct EGL quad window while user sees flashing; use logs (post rc=0, sendFrame skipping glReadPixels, quad path active skipped CPU copy/post) + user visual confirmation.

## blackberry-9395 stock viewport/DPR + direct quad notes (2026-12-24)
- Stock density: `work/WebKit-BB10/Source/WebKit/blackberry/Api/WebSettings.cpp`: DPR = round(avg PPI)/160; Classic display 720x720 physical 62x62 mm -> 295/160=1.84375; logical screen 391x391; content WebView 720x690 physical -> inner 390x374 CSS.
- `AcceleratedBackingStore::syncQuadState` sends toplevel size to WebProcess; must multiply logical width/height by `wpe_view_get_scale()` for direct Screen presenter (otherwise presenter window is 390x374 and page appears quarter-size).
- Engine API/Screen geometry stays physical; WPE toplevel/view logical size is `round(physical/scale)`; touch/pointer coordinates divide by scale before WPE events.
- Direct quad initial transparent canvas shows black unless fragment shader composites premultiplied texture over white: `vec4 c=texture2D(frame,uv); gl_FragColor=vec4(c.rgb+(1.0-c.a),1.0);` Do not clear-white every frame or set WebView background white: both caused initial content blank until scroll.
- Physical touch injection `bb10-swipe-s4` MOVE events did not arrive at app BPS in tests (TOUCH/RELEASE did); script `touch down/move/up` in appdata `app/native/script.txt` (UDP 8766) verified WPE scrolling after scaling (scrollY 270->1231). `script.txt` line `sleep 600000` blocks browser.c UI/BPS loop—use empty script for live touch tests and append commands later.
- Final clean hashes: bar b1ab... replaced final f93874a36909a8aeb39192f93c34babb; main 374700149 55220; engine 2573361011 680360; WPE 1043810934 103808944; STAGE_ID 7973d6ed93b04676568cc5cd09ebf35f.

## Session 2 final (2026-12-24)
- Final bar md5 c2cddec97656d237d058db1d933759b8; main cksum 3042922961 55228; engine cksum 1649897756 681660; WPE cksum 29739485 103803120; STAGE f57f02aed3227d9f0c18b18d263be9e9.
- WPE changes in .cache source: SkiaPaintingEngine CPU tiles + DDL off QNX; SkiaBackingStore wait + tile texture init + white opaque clear; SkiaCompositingLayer full clear; AcceleratedSurface always-white background clear + alpha-over-white shader; WPEWebViewPlatform scroll phases. Engine: white WebView background, resize nudge on load finished, directtouch/fling; browser.c script polling opt-in. JITPropertyAccess debug fprintf removed.
- Verified evidence: analysis/redflagdeals/final3_top.ppm, final3_scroll.ppm, cf1..cf4.ppm, cpu_seq.ppm, f2_seq.ppm. Physical swipe with app pid works; tap click works. RFD modal black strip is the JPEG content itself.

## Session 3 final
- Final hashes: bar md5 c0061caa307be8c4e06581793cd4992a cksum 1184081435 139680249; main cksum 3670534521 55308; engine cksum 4054988895 686644; WPE cksum 2724570454 103803404; STAGE a21506fd518f586cc75269f4934e6baf.
- Engine source now includes hybrid touch, long-press/pinch, modal scroll injection. WPE source includes posix_spawn QNX launcher, gesture disable env, CPU tile rasterization, scroll phases, full clear/shader fixes.
- Phone app currently runs from /dev/shmem/var final libs; STAGE marker needs to match a215... for final restart; package WPE lib on phone is older due slow eMMC writes — install Browser10Self.bar for a consistent package.

## Session 6 (2026-12-26): scroll smoothness + single-pass branch
- Branch `single-pass` created from `direct-rendering` (uncommitted work carried over).
- Frame timing before: 62 ms median (send 55 = presentQuad 20 + IPC round trip 35; post 11). After: 16 ms median (p90 25): paint 3, swap 1, did 1, send 10 (presentQuad 8: make 4, draw 1, swap 3, post 0, back 1), IPC 0. UI gap median 19 ms.
- Fixes: conditional non-passive wheel listener only while html.style.overflow==='hidden' (MutationObserver); fling uses actual dt; sync() skips fence in quad path; sendFrame calls frameDone directly + UI frameDone suppressed via wpe_toplevel_bb10_quad_enabled(); removed explicit screen_post_window after eglSwapBuffers (QNX EGL posts from swap). Cleaned timing logs + browser.c logWindows.
- Final: bar md5 a49daf2cd3f3b01cd177705efdff2f7f cksum 21118176 139694741; main 2167381893 60152; engine 2083429870 688064; WPE 3618434686 103803388; STAGE 097deb883278cd5391a80b5d62002827. Installed on 9395, RAM stage re-staged, modal redirect verified.
- Build source is `.cache/src/wpewebkit-dfg/`; snapshot `engine/direct-rendering/AcceleratedSurface.cpp` synced. Build WPE: `docker exec bb10-wpe-build bash -lc 'cmake --build /cache/build/wpe-dfg --target WebKit -j4'` (~50-70 s). Push lib: `ssh -C blackberry-9395 'cat > /dev/shmem/var/libWPEWebKit-2.0.so.1' < ...` then chown devuser:dev0. Always slay app first (app/native/browser, WPEWebProcess, WPENetworkProcess, io.github.browser10).
- Next: single-pass rendering experiment — Skia directly to Screen window surface (drop FBO texture + presenter quad pass).
