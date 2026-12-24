# Stock Browser baseline vs WPE (blackberry-9395, 2026-12-24)

Goal: pause WPE reset experiments, establish what the stock BlackBerry browser
does under comparable conditions (system telemetry, writable state, mappings,
foreground/background, network), and reproduce that behavior to confirm it is
stable before changing WPE.

## Stock Browser launch / processes

Launched from home-screen Browser icon. Three `app/native/browser` processes:
- `49348809` — UI process (maps fonts, grows with chrome/state).
- `49348810` — idle/helper process (`map_phys=0`, static counters at 37/32).
- `49479878` — web content/renderer process (grew strongly on page load; maps
  page fonts).

Device/package: `sys.browser.gYABgJYFHAzbeFMPCCpYWBtHAm0` (Browser 10.3.3,
build 16). Manifest has `run_when_backgrounded`, `access_shared`,
`access_internet`.

## Mappings

Idle / after local Wikipedia (`wiki.html`):
- All three map `/base/usr/lib/libwebkit.so.0.1`,
  `libwebkitplatform.so.0.1`, `libwebview.so.2.0`,
  `/base/usr/share/icu/icudt49l.dat` (read-only `/base`), plus ~99 shared
  objects total mostly under `/base/usr/lib` and `/base/lib`, and app
  `/apps/sys.browser.../native/resources.rx` (1.3 MB).
- UI and UI/renderer map font files from
  `/base/usr/fonts/font_repository/monotype/*.ttf` and prebuilt fontconfig
  caches under `/var/fontconfig/*.cache-3`. Renderer after wiki mapped many
  more fonts (SlatePro, arial, arialbd, malgun, UniversNextArabic, etc.).
- Address-space sizes: idle UI 124.7 MB / helper 64.8 MB / renderer 79.1 MB;
  after wiki: 126.4 / 64.8 / ~142 MB mapped; renderer physical ~38 MB,
  shared ~72 MB. No reset.
- WPE contrast: WPE app/WebProcess/NetworkProcess map runtime libraries
  (`libWPEWebKit-2.0.so.1` 103 MB, glib/gio/soup/openssl, injected bundle,
  ICU `icudt76l.dat`) from `/apps/io.github.browser10.../native/...` plus
  `/base` graphics drivers and system libs. WPE mapped **no font files** and
  no fontconfig cache; its `FONTCONFIG_FILE` points at
  `/usr/share/fonts`/`/usr/local/share/fonts` which do not exist.

## Writable state

Stock browser actively writes on eMMC and remains stable. During the local
wiki load it updated under
`/accounts/1000/appdata/sys.browser.gYABgJYFHAzbeFMPCCpYWBtHAm0/data/`:
- `webviews/hsts.db` (SQLite, 24 KB)
- `webviews/cookieCollection.db-wal` (SQLite WAL, 57 KB)
- `webviews/cache/f_4bc2c85` = 363,745 bytes (exact wiki.html body), plus
  cache files `data_0`, `data_1`, `data_2` (and `data_3` from the earlier Bing
  search page)
- `webviews/WebpageIcons.db`, certificate `.pem` files
- `chrome/cookieCollection.db-wal`, `chrome/localstorage/local__0.localstorage`,
  `chrome/database/local__0/0000000000000001.db`, `chrome/SafeBrowsing Bloom_new`
- core DBs (`hsts.db`, `cookieCollection.db`, `certificates/certdb.db`)
  existed from an earlier 2026-12-23 run and were updated/opened.

No reset occurred despite all this eMMC write activity. This shows generic
eMMC/SQLite cache writes are not sufficient to trigger `vm_pageio@301`.

WPE contrast: WPE writable state under app data is `.cache/wpe/{HSTS,
WebKitCache,CacheStorage}`, `.local/share/wpe/{storage,mediakeys}`, `tmp`,
`debug-log.txt`, `logs/log`; HSTS SQLite is created/touched at app start.
WPE has `WebKitCache/Version 17/Blobs` but no per-page cache file observed
before reset.

## System telemetry

- Stock idle before local page: `MemFree ~1.24 GB`, Active 861 MB,
  Active(anon) 215 MB, Active(file) 646 MB, Dirty/Writeback 0.
- Stock during/after local wiki (telemetry 07:15:17-07:15:38):
  `MemFree` fell ~1.13 GB -> ~1.13 GB (later ~1.04 GB after all tests);
  Active(file) ~722-728 MB, Active(anon) ~241 MB; renderer page faults
  `flt_read 1791->2088`, `flt_write 803->903`, `map_size 127.5->141.6 MB`,
  `map_phys 44.6->38.0 MB`; UI `flt_write 2858->2949`,
  `map_size 129->130.8 MB`; helper unchanged. No reset; process counters
  settle after load.
- WPE baseline local wiki trigger: reset at 06:30:26 with `MemFree ~1.17 GB`,
  Active(file) ~695 MB, Active(anon) ~232 MB, Dirty/Writeback 0; WPE page
  faults had begun rising in app/NetworkProcess/WebProcess. So both run with
  >1 GB free and no dirty pages; memory exhaustion is not the differentiator.

## Network behavior (local page)

- Stock browser via `bb.action.OPEN` invocation loaded the same local page:
  server received `GET /wiki.html HTTP/1.1` (from 192.168.0.91), then
  `GET /dot.gif HTTP/1.1` (16 image refs), then `GET /favicon.ico` (404).
  It also had loaded a remote Bing search page over HTTPS earlier.
- WPE baseline: `GET /wiki.html` + `GET /dot.gif` from the Mac server, then
  kernel reset ~4 s later (before finish).
- User-Agent on device (`/pps/services/browser_user_agent`):
  `Mozilla/5.0 (BB10; Touch) AppleWebKit/537.35+ ... Mobile Safari/537.35+`.

## Foreground/background

- Stock browser runs foreground fullscreen (`navigator/state`
  `fullscreen::49348809`, `isDeviceLocked::notLocked`) on the wiki page.
- Display power-off/on (via `bb10-display-on`) did not lock the device in
  this state; synthetic bottom-bezel swipes did not trigger the system
  home/active-frame gesture (injected touch reaches app UI but not navigator
  gesture handling), so backgrounding via gesture was not achieved.
- `create-launcher` PPS / `bb.action.OPEN` attempts to launch Clock/Settings
  and switch away from Browser started helper processes or were ignored;
  Browser stayed the fullscreen app.
- Still to complete: background behavior and repeated network behavior
  (e.g., reload/meta-refresh page) once a reliable way to background/reload
  is available.

## Status

Stock browser baseline is stable for: local wiki page load foreground,
Bing HTTPS page load, SQLite/HSTS/cookie/cache writes on eMMC, font/ICU/
runtime mappings from `/base` + app resources, and >1 GB free memory.
No reset occurred on any stock-browser test.

## Background / locked and foreground resume (completed)

At 07:26 the stock browser went to the locked/background state naturally
(`isDeviceLocked::screenLocked`, `fullscreen::0`) while remaining the running
app. Observed for 25+ seconds:
- PIDs 49348809 / 49348810 / 49479878 stayed alive; no crash/restart.
- Renderer (`49479878`) mappings shrank: `map_size 138.16 -> 129.36 MB`,
  `map_phys 35.8 -> 26.8 MB`; UI `map_size ~126.4 MB`, `map_phys 22.8 MB`;
  helper unchanged.
- All `flt_read`/`flt_write` counters froze (renderer stayed 2089/903, helper
  37/32; UI settled at 2053/3215).
- No new network requests were logged by the host HTTP server.
- `MemFree` rose ~1.049 GB; Dirty/Writeback 0.

Unlock via swipe restored the browser to foreground (`fullscreen::49348809`,
notLocked):
- Same PIDs; page still displayed at the same scroll position; no reload
  request in the HTTP server log.
- UI process did ~40 additional page-table writes (`flt_write 3215 -> 3255`);
  renderer stayed at the reduced mapping size and frozen fault counters.
- No reset.

## Comparison summary for WPE baseline

| Area | Stock Browser (stable) | WPE (before pause) |
|---|---|---|
| Processes | 3x `app/native/browser` (UI, idle helper, renderer) | app/UI, `WPEWebProcess`, `WPENetworkProcess` |
| Runtime mappings | `/base/usr/lib/libwebkit.so.0.1`, libwebkitplatform, libwebview, `/base/usr/share/icu/icudt49l.dat`, ~99 `/base` libs; app `resources.rx` 1.3 MB | app-package `libWPEWebKit-2.0.so.1` (103 MB), glib/gio/soup/openssl, injected bundle, `/apps` ICU `icudt76l.dat`, `/base` graphics drivers |
| Fonts / fontconfig | maps many `/base/usr/fonts/font_repository/monotype/*.ttf` and `/var/fontconfig/*.cache-3` caches | no font files or fontconfig cache mapped; `FONTCONFIG_FILE` points at nonexistent dirs |
| Writable state | `data/chrome` + `data/webviews` SQLite HSTS/cookies (incl. WAL), localStorage, database, certs, WebpageIcons, cache files (`f_4bc2c85` = 363,745-byte wiki body, `data_0..3`) all on eMMC | `.cache/wpe/HSTS` sqlite touched at startup, WebKitCache/CacheStorage, `.local/share/wpe`, tmp/logs on eMMC; no per-page cache file observed before reset |
| Network | wiki load: `GET /wiki.html`, `GET /dot.gif`, `GET /favicon.ico` (404); also loaded Bing over HTTPS; no reset | wiki load: `GET /wiki.html`, `GET /dot.gif`; reset ~4 s later |
| Telemetry during load | MemFree ~1.13 GB; Active(file) ~725 MB; Active(anon) ~241 MB; renderer flt_read 1791->2088, flt_write 803->903, map 127.5->141.6 MB; no reset | reset at MemFree ~1.17 GB, Active(file) ~695 MB, Active(anon) ~232 MB, Dirty/WB 0; kernel `vm_pageio@301`, active aspace `devb-sdmmc` |
| Background/locked | process counters freeze, renderer maps shrink, no network, resumes same page, no reset | direct quad requires foreground (`screen_post_window` EBUSY when background/locked); background/locked wiki load earlier stalled without reset |

Stock baseline conclusion: loading the same local page, writing cache/SQLite/
cookie state to eMMC, mapping runtime/ICU/fonts from `/base` + app resources,
going background/locked and resuming are all **stable** on this device (no
reset). WPE's reset is therefore not explained by generic eMMC cache writes or
page complexity alone; behaviour differences to reproduce in WPE are the
font/fontconfig and system-runtime mapping pattern (stock uses `/base` rcfs), the
standard Browser cache/SQLite write behavior, and the suspend/freeze/resume
behavior.
