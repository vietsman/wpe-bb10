# 2026-12-24 05:14:34 GMT kernel reset on blackberry-9395 during reddit.com load

Trigger: API call `loadURL(id=1, https://www.reddit.com/)` in the running
Browser10 self-app (direct quad path). The call returned `load OK`; the next
status query timed out as the phone reset itself.

Evidence:
- `/var/log/system.info`: Reset 13, Reset Cause = `0x00000100 kernel`,
  Reset Initiator = `procnto-smp-instr`, Boot Reason = 5 system reset,
  time of reset = Thu Dec 24 05:14:34 GMT 2026.
- `slog2info -r`: reset-cause logged `HW_RESET_AP_WD`,
  `reset-cause: kernel panic/watchdog reset detected, save logs and initiate hard reset`,
  `quip is disabled, won't save logs`; boot-time memory `FreeMem:1825MB/2048MB`.
- `kringbuffer_reset_preserved.tmp`: `Shutdown[0,0] S/C/F=5/4/3` with
  faulting instruction `fe17609c (vm_pageio@301)`, active aspace
  `proc/boot/devb-sdmmc-rim-msmsdcc` (same `vm_pageio@301` signature as the
  2026-12-13/14 incidents in `engine/docs/INCIDENT-2026-12-13.md` and
  `INCIDENT-2026-12-14.md`).
- App log ends normally after `BB10 quad: presenter ready ...`; no app fatal
  crash or WPE abort line.

No reboot/remount/kill-system-service command was issued. The only action
before the reset was the API loadURL call.

## Second reset (after reloading reddit)

On 2026-12-24 05:22:51 GMT, reloading https://www.reddit.com/ in a freshly
launched app on the same device reset the phone again (~3-6 s after load OK).
The URL had reached the reddit js_challenge redirect page when the phone
disappeared.

Evidence (`reset2-*` files):
- Reset Cause = `0x00000100 kernel` at 05:22:51 GMT, initiator
  `procnto-smp-instr`; reset-cause logged `HW_RESET_AP_WD`,
  `kernel panic/watchdog reset detected, save logs and initiate hard reset`;
  hard reset (`0x505`) at 05:22:52.
- `reset2-kringbuffer.tmp`: same `Shutdown[0,0] S/C/F=5/4/3`, faulting
  instruction `fe17609c (vm_pageio@301)`, active aspace
  `proc/boot/devb-sdmmc-rim-msmsdcc`.
- Faulting thread this time: `[1]PID-TID=14270499-6` =
  `.../app/native/libexec/wpe-webkit-2.0/WPENetworkProcess` (the app's network
  process, thread 6).
- App log ends normally after `BB10 quad: presenter ready ...`; no userspace
  crash/abort.

This repeats the same QNX kernel page-I/O assertion on the second reddit load.
The local alternating-color page ran for a 5-minute soak without a reset on
this device; the failure correlates with a page/network load touching runtime
pages mapped from eMMC while the SDMMC driver is doing page I/O.

## Third reset: controlled local Wikipedia trigger (baseline)

On 2026-12-24 06:30:20 GMT, with the app foreground on the local
alternating-color page and host telemetry polling once per second, I called
`loadURL(id=1, http://192.168.0.100:8123/wiki.html)` (local 363 KB stripped
Wikipedia page served from the Mac). `loadURL` returned OK; the phone dropped
off the network by 06:30:24 and returned after reboot.

Evidence (`baseline/reset3-*`):
- Reset 12 at 06:30:26 GMT: `Reset Cause = 0x00000100 kernel`, initiator
  `procnto-smp-instr`; Reset 13 at 06:30:27 GMT: hard reset (`0x505`).
- `reset3-kringbuffer.tmp`: same `Shutdown[0,0] S/C/F=5/4/3`, faulting
  instruction `fe17609c (vm_pageio@301)`, active aspace
  `proc/boot/devb-sdmmc-rim-msmsdcc`. Faulting thread `[0]PID-TID=1-14`
  (`proc/boot/procnto-smp-instr`); `[1]PID-TID=1-9` kernel thread; a `pidin`
  telemetry process was also present in the ring.
- `reset3-telemetry.log` (1 s samples): MemFree ~1.17 GB, Active(file)
  ~695 MB, Active(anon) ~232 MB, Dirty/Writeback 0 throughout. Last sample at
  06:30:20: app flt_read 5508->5515, flt_write 711->714; NetworkProcess
  flt_read 1595->1630, flt_write 595->699, map_size 85.9->86.9 MB;
  WebProcess flt_read 2445->2553, flt_write 4714->4717, map_size
  146.0->148.1 MB. (QNX vmstat `flt_read`/`flt_write` are page faults, not
  disk I/O counters.)
- App log ends normally at `BB10 quad: presenter ready ...`; no fatal lines.
- Baseline inventory (`baseline/inventory.txt`, `mappings.txt`,
  `cache-and-mem.txt`, `fonts.txt`, `tools.txt`): app/WebProcess/NetworkProcess
  map app-package libs, ICU data, injected bundle and `/base` graphics/system
  libs from eMMC; writable state under appdata `data/` includes
  `.cache/wpe/HSTS/hsts-storage.sqlite`, `.cache/wpe/WebKitCache`,
  `.cache/wpe/CacheStorage`, `.local/share/wpe`, `tmp/`, `debug-log.txt` and
  `logs/log`.

## H1a/H1b cache-dir isolation tests (local Wikipedia trigger)

- Baseline trigger (reset3, 06:30:26): `loadURL wiki.html` returned OK, reset
  within ~4 s.
- **H1a:** marker `data/ram-xdg-test` + `data/ram-tmp-test`; app sets
  `XDG_CACHE_HOME=/dev/shmem/bb10test/cache`,
  `XDG_DATA_HOME=/dev/shmem/bb10test/data`,
  `XDG_CONFIG_HOME=/dev/shmem/bb10test/config`,
  `TMPDIR=/dev/shmem/bb10test/tmp`, HOME remains appdata for logs.
  - First attempt was likely background/locked (trigger 23 s after launch);
    page stalled at 0.382, no reset. Not counted as pass.
  - Foreground run (`?run=3`, 06:46:30): page finished naturally
    (`title=BlackBerry 10 - Wikipedia`), phone stayed up, same PIDs, no new
    reset; libsoup logged `Failed to execute query: disk I/O error` on the
    RAM HSTS sqlite file; eMMC HSTS file untouched. Repeat (`?run=4`,
    06:47:10) also did not reset.
- **H1b:** only `ram-tmp-test` (TMPDIR in RAM; XDG cache/data/config back on
  eMMC). Foreground trigger `?h1b=1` at 06:50:26 returned OK; phone reset.
  - Reset 12 at 06:50:30 GMT (`0x100 kernel`), hard reset 06:50:31 GMT.
  - `reset4-kringbuffer.tmp`: same `vm_pageio@301`, active aspace
    `devb-sdmmc-rim-msmsdcc`; faulting thread this time
    `[0]PID-TID=96895186-1` = `WPEWebProcess`; kernel thread 1-3.
  - `reset4-telemetry.log`: last sample 06:50:23 (pre-trigger) MemFree
    ~1.19 GB, Active(file) ~682 MB, Dirty/Writeback 0.
- Conclusion so far: moving TMPDIR alone does not prevent the reset; moving
  XDG cache/data/config off eMMC (H1a) did prevent it in two foreground loads.
  Next: H1c (XDG in RAM, TMPDIR on eMMC).

- H1c (XDG cache/data/config in RAM; TMPDIR back on eMMC): foreground local
  wiki load did not reset; first WebProcess stalled at 0.337 and engine
  restarted it (auto-restart enabled in this test build), after restart page
  completed (`title=BlackBerry 10 - Wikipedia`), phone stayed up. Shows XDG
  redirection alone avoids reset, but WPE behavior was altered relative to
  stock browser.
- H1d (cache-only marker) test was set up but paused before running at user
  request. WPE markers were removed and WPE app stopped.
- Stock Browser baseline comparison archived in `stock-baseline/`; stock
  browser loaded the same local wiki page, wrote SQLite/cookie/cache files to
  eMMC, mapped fonts/ICU/runtime, and went through locked/background and
  foreground resume with no reset. See `stock-baseline/README.md`.

- Stock-aligned follow-up (2026-12-24 ~07:51 GMT): after deploying fontconfig
  mapped to /base fonts + /var/fontconfig caches and normal eMMC writable
  state, loading the local wiki page in WPE (GET /wiki.html + /dot.gif logged
  at 07:51:48) again made the phone unreachable. Reset record not yet
  collected; phone was still unreachable at 08:02 GMT.

## Fifth reset: WPE with stock-aligned fonts/eMMC state (reset 5)

At 07:51:48 GMT, after deploying fontconfig mapped to `/base/etc/fontconfig`
(`/base` fonts + `/var/fontconfig` cache-9 files) and normal eMMC writable
state, I loaded the local wiki page in WPE (app foreground, no suspend log
lines). Server logged `GET /wiki.html?wpe_stockmatch=1` and `/dot.gif`.
The phone became unreachable and returned later.

Evidence (`baseline/reset5-*`):
- Reset 12 at 07:51:53 GMT: `Reset Cause = 0x00000100 kernel`, initiator
  `procnto-smp-instr`; Reset 13 at 07:51:54 GMT: hard reset `0x505`.
- `reset5-kringbuffer.tmp`: same `Shutdown[0,0] S/C/F=5/4/3`, same
  `instruction[fe17609c] (vm_pageio@301)`. Active address space this time is
  `PID=5197897 PF=01000010 "base/usr/sbin/net_pps"` (previous resets showed
  `devb-sdmmc-rim-msmsdcc`). Kernel thread `[0]PID-TID=1-10`
  `procnto-smp-instr`; `[1]PID-TID=432816188-1` `proc/boot/pidin`
  (telemetry poller).
- `reset5-telemetry.log`: last sample 07:51:47 (before load):
  MemFree ~1.05 GB, Active(file) ~789 MB, Active(anon) ~263 MB,
  Dirty/Writeback 0; WPE map sizes app 92.7 MB, Network 85.9 MB, Web 149.0 MB.
- `reset5-app-logs.log` ends normally at fontconfig warnings; no
  `view ... suspended/resumed` lines — lifecycle suspend did not trigger.
- Conclusion: fontconfig alignment and eMMC writable-state restoration alone
  did not prevent the WPE page-load reset. The active aspace in the preserved
  ring can vary (now `net_pps`, previously `devb-sdmmc`); the common element
  remains `vm_pageio@301` under kernel page I/O.

## Sixth reset and network-path isolation (reset 6)

After reset 5, two controlled no-network renders of the same stripped wiki
content were tested with WPE:
1. `file://.../wiki_file.html` was displayed as plain text (WebKit's
   file:// MIME fallback; engine snapshot shows raw HTML source, title empty).
   Stable, no reset.
2. `loadHtml` with the full 363,825-byte HTML and `dot.gif` replaced by 1x1
   data URIs (no HTTP requests) rendered the real document (`title=BlackBerry
   10 - Wikipedia`). WebProcess mappings grew from ~149 MB to ~197 MB
   mapped / ~33 MB physical and flt_read/flt_write rose to 3504/1662; stable,
   no reset. Engine page state remained valid after lifecycle
   `view 1 suspended (background/locked)` → `view 1 resumed (foreground)`
   cycles.

Then HTTP was isolated to loopback only:
- Started an on-phone loopback HTTP server on 127.0.0.1:8123 serving
  `wiki_file.html` as `/wiki.html` plus `/dot.gif` (server log archived).
- Called `loadURL http://127.0.0.1:8123/wiki.html` at 08:20:17 GMT while WPE
  was foreground.
- Phone dropped; reset 12 kernel at 08:20:20 GMT, hard reset 08:20:21 GMT.
  `reset6-kringbuffer.tmp`: same `Shutdown[1,1] S/C/F=5/4/3`, same
  `vm_pageio@301`, active aspace `proc/boot/devb-sdmmc-rim-msmsdcc`,
  faulting thread `[0]PID-TID=14389449-1` = `WPEWebProcess`; telemetry pidin
  not in ring. `reset6-telemetry.log` last sample 08:20:15 (pre-trigger).
- Loopback server log only recorded `listening` (request/body was likely in
  progress when the system reset).
- App log ends with normal fontconfig warnings plus lifecycle
  suspend/resume pairs; no fatal.

Conclusion: HTML parsing/layout/fonts/memory and loopback-less rendering are
stable; the trigger requires the HTTP/navigation path through WPE's network
stack (`WPENetworkProcess`) or its interaction with WebProcess, not WiFi/net_pps
or external network latency.

## Seventh reset: loopback standalone HTML (no subresources)

After the server-side and lifecycle checks, a loopback-only HTTP server on
127.0.0.1:8123 served the same standalone wiki HTML (data-URI images, no
subresources). `loadURL http://127.0.0.1:8123/wiki_standalone.html` at
08:29:55 GMT while WPE was foreground made the phone unreachable immediately
(telemetry last sample 08:29:55). Phone still unreachable at 08:38 GMT;
reset record not yet collected. This is the one remaining reset test; further
device loading tests are stopped for static work.

## Static path comparison (loadHtml stable vs HTTP loadURL reset)

- `webkit_web_view_load_html` -> `WebPageProxy::loadData` -> UI process sends
  `Messages::WebPage::LoadData` directly to WebProcess. No NetworkProcess and
  no HTTP path. This rendered the same 363 KB HTML with no reset.
- `webkit_web_view_load_uri("http://...")` -> `WebPageProxy::loadRequest` ->
  WebProcess `WebResourceLoader`/network process resource loader ->
  `NetworkProcess` (libsoup/GIO/GLib) -> IPC response data back to WebProcess.
  Loopback-only HTTP still resets, so it does not require WiFi/net_pps or
  external network latency.
- QNX IPC/shared memory facts from the build: `HAVE_SHM_ANON=0`,
  `HAVE_LINUX_MEMFD_H=0`; `SharedMemoryUnix.cpp` falls back to
  `shm_open("/WK2SharedMemory.<rand>", O_CREAT|O_RDWR)` + `shm_unlink`;
  `ConnectionGLib.cpp` uses QNX `SOCK_DGRAM` socketpair;
  `UnixMessage.h` sends IPC bodies >4 KB out-of-line via `SharedMemory`.
  `NetworkProcess` maps libsoup/GLib/GIO/libWPEWebKit from `/apps` qnx6 eMMC;
  stock maps its runtime/ICU/fonts from `/base` rcfs and writes caches to
  qnx6, while WPE HTTP load executes new NetworkProcess/lib libsoup/GIO code
  pages from `/apps`.
- Static candidates to audit next: QNX fallback shared-memory/IPC large
  response path; NetworkProcess first-HTTP code page-ins from `/apps` eMMC;
  NetworkResourceLoader/DidReceiveData data chunking; QNX SOCK_DGRAM
  out-of-line fd passing; any libsoup/GIO write or temp-file path not visible
  in appdata cache tree.

## Seventh reset collected (reset 7)

Reset 12 at 08:29:58 GMT: `Reset Cause = 0x00000100 kernel`, initiator
`procnto-smp-instr`; Reset 13 at 08:29:59 GMT: hard reset `0x505`.
`reset7-kringbuffer.tmp`: `Shutdown[0,0] S/C/F=5/4/3`, same `vm_pageio@301`;
`[0]PID-TID=1-3` `procnto-smp-instr`, active aspace
`proc/boot/devb-sdmmc-rim-msmsdcc`; `[1]PID-TID=14536848-1` `WPEWebProcess`.
App log ends normally at fontconfig warnings (no suspend/resume/fatal).
`reset7-telemetry.log` last sample 08:29:55 (pre/near trigger, MemFree ~1.18 GB).
Loopback standalone HTML (no subresources) confirmed trigger needs HTTP path
only. Evidence archived as `baseline/reset7-*`.

## Eighth reset: RAM-staged runtime, loopback standalone HTML

After Step 1 static verification and Step 2 flat RAM runtime staging
(candidate 1), all WPE/network libraries, child executables, injected bundle,
ICU, CA bundle, engine lib and GIO TLS module were mapped from
`/dev/shmem/var` (+ `/dev/shmem/var/tmp`); only the UI executable `main`
remained mapped from `/apps`. Mappings and hashes are recorded in
`baseline/ramstage1-verification.txt`.

Controlled loopback standalone HTML load at 09:53:56 GMT returned OK; phone
dropped by 09:54:04. Reset 8 evidence:
- Reset 12 at 09:53:58 GMT: `Reset Cause = 0x00000100 kernel`, initiator
  `procnto-smp-instr`, PMIC `0x0405948d`, ASIC `0x11490000`; Reset 13 at
  09:53:59 GMT hard reset `0x505`.
- `reset8-kringbuffer.tmp`: same `Shutdown[1,1] S/C/F=5/4/3`,
  `instruction[fe17609c] (vm_pageio@301)`; faulting thread
  `[0]PID-TID=18837637-1` = `/dev/shmem/var/WPEWebProcess`, active aspace
  `proc/boot/devb-sdmmc-rim-msmsdcc`.
- `reset8-app-logs.log`: normal startup/fontconfig warnings; no fatal.
- `reset8-telemetry.log` last sample 09:53:55: page faults rose in app
  (`1446->1453`), NetworkProcess (`1595->1629`), WebProcess (`2568->2774`);
  MemFree ~1.05 GB. Appdata cache files were unchanged since 09:52 (only HSTS
  sqlite/salts; no WebKitCache Records/Blobs appeared).
- Conclusion: moving the entire WPE runtime/network stack to RAM did not stop
  the HTTP-triggered reset. Next candidate: redirect WPE XDG state dirs to
  `/dev/shmem/var` (off eMMC).

## Resolution: WPE XDG state moved to /dev/shmem/var (candidate 2)

After reset 8 (RAM-staged runtime, eMMC XDG state still active), candidate 2
set `XDG_CACHE_HOME`, `XDG_DATA_HOME` and `XDG_CONFIG_HOME` to
`/dev/shmem/var` while keeping HOME/TMPDIR on appdata eMMC. WebKit created its
state tree under `/dev/shmem/var/wpe` (CacheStorage, storage, mediakeys and
salt files); eMMC `.cache/wpe` HSTS/WebKitCache files stopped being written
(mtimes unchanged).

Verified on blackberry-9395 with the installed package
(libWPEWebKit md5 495b7096..., main cksum 3011807461 54896, bar md5
f16e620d...):
- 17:34:36-17:35:18: loopback host-server loads of `wiki_standalone.html`
  twice and `wiki.html`+`dot.gif` once, all titled "BlackBerry 10 - Wikipedia".
- 17:36:02 https://example.com; 17:36:50 and 17:37:11 https://www.reddit.com/
  (titled "Reddit - The heart of the internet").
- Fresh relaunch 17:38:19-17:38:31: five forced-200 `wiki_standalone.html?r=1..5`
  loads all rendered Wikipedia; 17:38:35 Reddit load rendered; 20 s idle soak
  kept same PIDs, health OK.
- No kernel reset occurred; `/var/log/system.info` latest reset remains
  Reset 13 (09:53:59, reset 8). Mappings/telemetry prove all WPE/network libs
  still come from `/dev/shmem/var` while XDG state now also stays in RAM.
Evidence: `baseline/ramxdg1-*` logs/verification file.

## Cookie persistence retained on eMMC; HSTS/cache stays in RAM (final)

Further isolation after candidate 2:
- Cookie persistent storage was explicitly enabled via
  WebKitCookieManager::set_persistent_storage(SQLITE) at
  `$HOME/.local/share/wpe/cookies.sqlite` on appdata eMMC while keeping
  XDG_CACHE_HOME/XDG_DATA_HOME/XDG_CONFIG_HOME at `/dev/shmem/var`.
  Verified stable: `cookie_test.html` set `wpe_emmc=1`, wiki loads stayed up,
  and after app restart the SQLite DB retained the cookie.
- Putting the cache tree on eMMC (XDG_CACHE_HOME default, so HSTS,
  WebKitCache and CacheStorage on appdata eMMC) reproduced the reset on the
  first HTTP load at 18:52:28 GMT: kernel reset 18:52:34
  (`vm_pageio@301`, active aspace devb-sdmmc, faulting thread
  WPENetworkProcess 571748592-1), hard reset 18:52:36. Evidence baseline/reset9-*.
- Final configuration: RAM runtime staging + XDG state dirs in
  `/dev/shmem/var`, cookie SQLite persistent storage on eMMC. Verified with
  `cookie_test.html` (wpe_final=1), 2x wiki_standalone, Reddit, app restart
  and `cookie_read.html` returning `Cookie read:wpe_final=1`; no reset,
  health OK, system.info still latest reset is reset 9 (18:52:36).
- Final hashes: bar md5 47404f1ff53821508dc2e66bcb3554a0; main cksum
  1761155357 55048; libbb10engine cksum 1263225051 679836; libWPEWebKit
  md5 495b7096db5e6b8d7caed563c5241ed2/cksum 3233939323 103813964.

## Stock Browser viewport/DPR parity (final, 2026-12-24)
Confirmed stock WebKit density rule from `work/WebKit-BB10`:
`deviceDPI = round(avg PPI)`, DPR = `deviceDPI/160`; Classic panel 720x720 px,
62x62 mm gives 295 DPI -> DPR 1.84375, logical screen 391x391 CSS px, page
viewport 390x374 CSS px above the 30 px bar. Added BB10 WPE screen scale and
logical screen size in `WPEDisplayBB10.cpp`, toplevel scale propagation in
`WPEToplevelBB10.cpp`, logical/physical conversion at engine WPE boundary in
`engine-service.cpp`, physical quad geometry in `AcceleratedBackingStore.cpp`,
and white-backing quad shader compositing in `AcceleratedSurface.cpp`.
Live phone (`whatismyresolution.com`) reports JS `390x374`, screen `391x391`,
DPR 1.8461538553; `final_proof.png` matches the stock screenshot values and
layout (391x391 / 390x374), rows 690-719 remain rgb(40,40,40). Scripted touch
scroll after scaling changed scrollY 270->1231; RedFlagDeals loaded 1.0000 in
mobile layout (`final_live_rfd2.png`). Final hashes: bar md5
f93874a36909a8aeb39192f93c34babb, STAGE_ID 7973d6ed93b04676568cc5cd09ebf35f;
main cksum 374700149 55220 (md5 8de97a6792a9ecb9971864edc2cc1e10);
libbb10engine cksum 2573361011 680360 (md5 9dd809c5fec96acdf71c0339d46408ec);
libWPEWebKit md5 28e9e0b6d727aa3ae8b108eca7737cdb/cksum 1043810934 103808944.

## Stock viewport/DPR experiment reverted
The stock-DPR scaling experiment was rolled back after user testing showed
partial-frame black holes from Skia target clearing and worse flicker/jitter/no
tap. Restored last known-good source/binaries: libWPEWebKit md5
62947ba592a8542bfa3a2dc393e571f7 (cksum 4190540008 103809152),
libbb10engine md5 309efda0d19c7d624f868c737b5fdec3 (cksum 148539731 679492),
main cksum 374700149 55220; final bar md5 04432f6da2e37b27730046c9060fdfe2,
STAGE_ID 6471f66996970a2caa9201bd157cb1f5. Viewport remains 720x690 above the
30px bar. Do not re-apply the 390x374 CSS scaling without a proper Skia
background/clear fix and live touch validation.

## Final viewport/full-height/clear fix (2026-12-24)
Reverted stock-DPR platform scaling; only page zoom 1.84375 applied per view
(720x720 viewport -> 390x390 CSS, full-length lines). Removed 30px bottom bar
(default view height 720). Fixed Skia black/flicker by clearing the target to
white every frame in `AcceleratedSurface::skiaClearColor`. Increased test-script
polling 150ms->2000ms in debugapp to avoid touch hitches. Final hashes: bar md5
6f5a9a077bb4a8123a9654d0c87f6fdc, STAGE_ID cff9fb5dec232d579347094741a1ca34,
main cksum 682314967 55220, libbb10engine cksum 4290705341 679524, libWPEWebKit
md5 0a3ce1196b2a2514bb7b500ab6d3ec21/cksum 3421496909 103808944. RFD 1.0000
live screenshot `final_full1.png`, two frames 0 diff, rows 690/719 white.

## Session 2 resolution (2026-12-24)
- Corrected earlier overclaims: always-white clear alone did not fix black bands.
- Fixed: transparent default WebView background (opaque white background + alpha-over-white shader); QNX/Adreno GPU tile corruption (CPU layer tiles, DDL off, wait for painting, initialize tile textures, white clear opaque tiles); full-target clear per composition; load-finished 1px resize nudge for stale layers after navigation; removed JIT putbyval fprintf; disabled browser.c script polling by default; directtouch tap/drag/fling + WPE scroll phases.
- Verified: RFD top/scroll/rapid fling captures clean (analysis/redflagdeals/final3_*.ppm, cf1..cf4.ppm, cpu_seq.ppm, f2_seq.ppm), physical tap click and swipe scroll work, logs clean. Remaining: no DOM touch events/pinch, CPU tiles + full clear cost, screen.width=720 via zoom 1.84375, occasional launch retry.
- Final hashes: bar md5 c2cddec97656d237d058db1d933759b8 cksum 2899566464 139679807; main 3042922961 55228; engine 1649897756 681660; WPE 29739485 103803120; STAGE f57f02aed3227d9f0c18b18d263be9e9.

## Session 3 (2026-12-24 late)
- Fixed DOM touch/multi-touch/pinch/long-press via hybrid touch forwarding + immediate direct scroll/tap; modal scroll no longer blocked by page html overflow lock (wheel redirect; verified 0→140 with modal fixed, tap close works); fixed intermittent QNX child spawn EBADF via posix_spawn direct client fd + app startup barrier (5/5 launches healthy, WebProcess respawn works).
- Final build hashes: bar md5 c0061caa307be8c4e06581793cd4992a cksum 1184081435 139680249; main 3670534521 55308; engine 4054988895 686644; WPE 2724570454 103803404; STAGE a21506fd518f586cc75269f4934e6baf.

## Session 4 smoothness (2026-12-25)
- 2 CPU tile threads, 60Hz glFinish presentation pacing, event-timestamped touch/fling; damage-only paint attempted then reverted (all-white skipped frames). Verified clean RFD render and rapid-swipe captures (`analysis/redflagdeals/sg1..3.ppm`, y=967, no black/blank). Final hashes: bar md5 5ce2e4d34be8e56e378a16e66833d325 cksum 296856785 139683677; main 348703983 55388; engine 1442775740 687048; WPE 114686712 103807348; STAGE 1a1e5546d9f95b8d9b88811f310bad6f.

## Session 4 remediation (2026-12-25)
Reverted Session 4 regression completely (glFinish/60Hz present pacing, 2 CPU tile threads, touch timestamp/fling changes). Restored exact Session 3 artifacts: main 3670534521 55308, engine 4054988895 686644, WPE 2724570454 103803404, STAGE a21506fd518f586cc75269f4934e6baf; rebuilt bar md5 b8902f1b751c4697000e18167472e29c cksum 3100993295 139680249. Verified RFD clean top/scroll captures (0 black, scrollY 1455).
