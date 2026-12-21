# Browser10 — Lightweight WPE WebKit with the Stock BB10 Browser UI

**Status:** draft v2 for approval
**Date:** 2026-12-11
**Target:** BB10 10.3.3.3216 (Q10, Classic)
**Decision:** use **WPE WebKit** (the lightweight embedded WebKit) as the engine, keep
the stock `sys.browser` UI, `weblauncher` and OS integration, and bridge the two with a
`libwebkit.so` compatibility shim.
**Working tree:** `/Users/alex/Documents/Browser10`

---

## 1. Executive summary

This is not a full desktop WebKit port. The engine target is a **minimal WPE WebKit
build**: HTML/CSS/JS, TLS networking, basic media off, WebGL/WebRTC/MSE/DRM off, one
web process where possible, small binary and memory footprint.

The catch is the UI. The stock browser is not a native UI: `chrome/browser.js` is an
HTML/JS app that runs inside the WebKit engine and calls `qnx.callExtensionMethod`
(`webview.*`, ~170 operations) and `webplatform.rpc`. `weblauncher` is the native host
that implements those calls on top of the BlackBerry `libwebkit` API
(`BlackBerry::WebKit::WebPage`, `WebSettings`, `BackingStore`, `WebPageClient`, …).
If we keep the stock UI, we must keep that contract.

**Architecture chosen:**

```
stock chrome/ (HTML/JS, unchanged where possible)
        │  qnx.callExtensionMethod("webview.*", ...)
        ▼
weblauncher (stock system binary, unchanged)
        │  BlackBerry::WebKit C++ ABI
        ▼
libwebkit.so  ← new compatibility shim (QCC 4.6.3 / Dinkumware ABI)
        │  C API only (WebKitWebView / libwpe)
        ▼
WPE WebKit minimal  ← new engine (clang 19 / libc++)
        │
        ▼
QNX backend: EGL + screen + input + fonts
```

Two C++ runtimes coexist: the shim must match `weblauncher`'s GCC 4.6.3/Dinkumware
ABI, while WPE and its dependencies use libc++. The boundary is C-only; no C++
objects, exceptions or RTTI cross it. This is the same pattern used elsewhere on BB10
to expose a modern C++ library to Cascades.

**Honest estimate:** the engine is lightweight, but the shim and dependency port are
not. A small team should expect **18–30 months** to a stock-UI beta; a solo engineer
**30–48 months**. The first proof (WPE renders on BB10 + the shim starts the stock UI)
is a **3–4 month** milestone and is the right first approval.

---

## 2. What changes and what stays

| Component | Today | After |
|---|---|---|
| Browser UI (`chrome/`, `browser.js`) | Runs in BB10 WebKit 537.35 | Unchanged ES5 app in WPE; small CSS compatibility patches |
| `weblauncher` | System host, provides `qnx`/`webview.*` | **Unchanged**; loads our shim instead of stock `libwebkit` |
| `libwebkit.so` | BB10 WebKit 537.35 API | New shim implementing the same ABI on WPE |
| Engine | 537.35, 34 MB | WPE WebKit minimal, embedded build |
| Platform layer | `libwebkitplatform.so` (network/TLS/graphics/fonts/input) | Kept for legacy services where useful; network/rendering move to WPE + new backend |
| `libwebview.so` (Cascades) | Links stock `libwebkit` | Still works if the shim is ABI-compatible; otherwise remains on the stock engine until phase 2 |
| System-wide engine | Stock | Browser-only first; system-wide after ABI proof |

Delivery is app-private first: `sys.browser` (or a side-by-side build of it) carries
`libwebkit.so` and the WPE libraries in its `native/lib`, and a `browser` wrapper sets
`LD_LIBRARY_PATH`. The stock engine remains as fallback.

---

## 3. Why the “lightweight” engine still needs a large compatibility layer

| Area | What the stock UI expects | What WPE gives | Work |
|---|---|---|---|
| Page lifecycle | `webview.create/loadURL/loadString/stop/reload/goBack/goForward` | WebKitWebView API | Map |
| Events | `webpage.loaded`, `title.updated`, `load.progress`, `favicon`, `obscured`, `new.navigation`, RPC callbacks | WPE signals | Map `WebPageClient` |
| Tabs | `tabCreate/tabDelete/tabSwitch`, per-view state | One WebKitWebView per tab | Implement |
| Input | touch, keyboard, IME, focus, selection, context menu, autofill, pointer | WPE backend input + WebKit API | Backend + mapping |
| Settings | ~77 `WebSettings` methods (cookies, cache, zoom, text autosizing, DNT, WebRTC, SSLv3, plugins, inspector) | WPE settings subset | Map, degrade, or stub |
| SSL | certificate details, handshake continue/reject, known certs | WPE TLS errors (libsoup/curl) | Map |
| Downloads | start/progress/pause/resume/cancel, filename | WPE download API | Map |
| Viewport | viewport, scale, scroll, zoom-to-fit, keyboard adjust, debug borders | WPE viewport/zoom | Map; visual differences |
| Selection | selection changed, expand, handles, TTS | WPE selection | Map or degrade |
| CSS | `-blackberry-fade`, `-blackberry-touch`, `-webkit-*` | Standard WebKit | Patch CSS/JS |
| Rendering | `BackingStore` tiles, `WebOverlay`, compositor | WPE EGL surfaces | Backend |

The `webview.*` surface in `browser.js` is ~170 methods. The plan is to implement the
**core** (page, tabs, navigation, input, settings, SSL, downloads), **degrade** the
visual/legacy ones (text autosizing, fade, overscroll, animated zoom, TTS), and
**stub** unsupported ones (WebRTC, MSE/EME, WebGL, plugins, notifications,
geolocation) with safe return values. The UI must boot and browse before parity work.

---

## 4. Work breakdown

Estimates are for one experienced engineer; a 2–3 person team compresses the calendar.

### WP1 — Baseline, ABI scope and delivery proof (6–8 weeks)

- Pull 10.3.3.3216 `weblauncher`, `libwebkit`, `libwebkitplatform`, `libwebview`, CA
  store and the browser package from the rooted phone.
- `nm -D --undefined-only weblauncher` and vtable inspection: list the
  `BlackBerry::WebKit::*` symbols and `WebPageClient` methods actually used. This is
  the shim's minimum API.
- Inventory `browser.js`: `webview.*`, `webplatform.rpc` payloads, event names, return
  values. Build a compatibility matrix (core / degrade / stub).
- Prove the loader: put a dummy `libwebkit.so` in the app's `native/lib`, load it via
  the `browser` wrapper and `LD_LIBRARY_PATH`, confirm with `/proc/<pid>/maps`.
  If `weblauncher` uses DT_RPATH or secure execution, test the root bind-mount
  fallback.
- Build the stock 537.35 engine from source (for baseline tests) using the
  WebKit-Platform headers (obtain or reconstruct) and QCC 4.6.3 `_cpp-ne`.

**Gate G1:** weblauncher import list + compatibility matrix; dummy shim loads; stock
engine builds and runs for comparison.

### WP1b — Extract the original API and generate the shim skeleton (2–4 weeks)

This is the step described as “extract the API from the original and port it to WPE”.
The extraction itself is mechanical and bounded:

1. Parse `Source/WebKit/blackberry/Api/*.h` for the class/method/vtable contract
   (`WebPage.h`, `WebSettings.h`, `WebPageClient.h`, `BackingStore.h`, …).
2. `nm -D --defined-only libwebkit.so` for the exported symbol set (578
   `BlackBerry::WebKit::*` symbols in the 10.3.1 build). Keep the same SONAME,
   class names and vtable order.
3. `nm -D --undefined-only weblauncher` and `libwebview` for the subset actually
   required at runtime. This is the real shim surface, not the full 578.
4. Generate a stub `libwebkit.so` with every required symbol and a safe default body
   (null/zero/false, no-op).
5. Link and start `weblauncher` against the stub; confirm the stock UI boots to a
   blank/empty page instead of crashing.
6. Produce `api-map.md`: each required method → WPE C API call / QNX backend /
   stub, with priority (core / degrade / omit) and the `webview.*` callers.

**What extraction does not do:** it does not port the behavior. `Api/WebPage.cpp` is
7,076 lines and pulls 200 internal WebCore headers; it is WebKit1/WebCore-internal
code. WPE exposes a WebKit2 C API with different internals, so each method body must be
re-expressed against WPE, not recompiled. The extraction gives the exact contract, a
testable skeleton, and a priority order driven by the stock UI.

**Gate G1b:** the stock UI starts against the stub; `api-map.md` exists and the
core/degrade/omit split is agreed.

### WP2 — WPE dependency port to QNX (4–8 months)

Build with the `bb10-cxx20` toolchain (clang 19 + libc++ 19.1.7), C libraries with the
same toolchain:

- GLib/GObject/GIO (C; main loop, threads, GObject)
- Cairo + Pixman (C; rendering)
- libepoxy (C; GL/EGL dispatch)
- libwpe (C; view backend interface)
- WPE WebKit (C++; minimal feature set)
- ICU (new enough for WPE; system 49 is too old), SQLite, libxml2/libxslt,
  libpng/libjpeg/libwebp as required
- Network: prefer WPE's **curl backend** to avoid libsoup; otherwise port libsoup
- Fonts: use BB10's fontconfig/freetype/harfbuzz where ABI permits, otherwise bundle

Feature flags for the lightweight build: video/audio/WebGL/WebRTC/MSE/EME/DRM off,
inspector off (or developer-only), accessibility optional, sandbox off, single web
process if WPE supports it.

**Gate G2:** `jsc` runs on the phone; WPE renders a simple page in a test app; measure
startup, RSS, binary size.

### WP3 — QNX/BB10 WPE backend (3–5 months)

- `libwpe` backend: EGL surface on BB10 `screen`, resize/orientation, frame callbacks.
- Input: touch, mouse, keyboard, IME (BB10 virtual keyboard), focus, scroll/zoom
  gestures, context menu.
- Clipboard, drag-and-drop, fullscreen, cursor, accessibility (optional).
- Use the stock `libwebkitplatform` input/screen helpers where they are C-friendly, or
  call `screen`/`libinput_client` directly.

**Gate G3:** MiniBrowser/WPE test app scrolls, types, rotates and resizes correctly on
Q10 and Classic.

### WP4 — Port the extracted API to WPE (4–8 months for core, 9–12 for full parity)

- Keep the extracted headers and ABI from WP1b unchanged; implement the method bodies
  against WPE's C API.
- Implement `WebPage`, `WebSettings`, `BackingStore`, `WebOverlay`,
  `WebPageCompositor`, `WebCookieJar`, `JavaScriptVariant`, `WebPageClient` callbacks.
- Map to WPE's C API: load/navigate, JS execution, cookies/storage, settings, zoom/
  viewport, input, focus/selection, downloads, auth/SSL, dialogs, console, history.
- Implement the `webview.*` operations the stock UI uses; return safe defaults for the
  rest.
- Keep the shim C++ to GCC 4.6.3/Dinkumware and the WPE side C-only. Verify with an ABI
  test that `weblauncher` links and starts.

**Gate G4:** stock UI boots, loads a page, navigates, opens tabs, settings and
downloads work; no ABI crash.

### WP5 — Stock UI compatibility and parity (3–6 months)

- Patch `chrome/` CSS/JS where the old engine's BlackBerry extensions are used
  (`-blackberry-fade`, `-blackberry-touch`, overscroll, fade colors); keep the visual
  design as close as possible.
- Test layout, animations, text selection, keyboard, context menus, SSL dialogs,
  bookmarks/history, invocation/PPS, private browsing, settings.
- Fix WPE-specific behavior (viewport, text autosizing, zoom, input focus).

**Gate G5:** UI parity checklist on Q10/Classic; no blocking visual/input regressions.

### WP6 — Performance, memory, packaging, security (3–6 months)

- Tune WPE feature flags, JIT, memory, process model, startup.
- Package app-private libs, versioning, rollback, crash logs.
- CVE tracking for WPE/deps; fuzzing; signed/unsigned `.bar` packaging.
- Optional: system-wide `libwebkit` replacement after browser-only stability.

**Gate G6:** startup ≤ stock + 30%; RSS ≤ stock + 30% (target lower); 72-hour soak;
rollback < 1 minute.

---

## 5. Feature triage (initial)

| Class | Features |
|---|---|
| **Core (must work)** | load URL/string/file, back/forward/reload/stop, tabs, title/URL/progress/favicon, cookies, cache, settings, zoom/scroll, touch/keyboard/IME, focus/selection, context menu, SSL errors/details, downloads, find-in-page, invocation, private mode |
| **Degrade (works, different)** | text autosizing, text fade, overscroll/kinetic scroll, animated zoom, autofill, TTS, reader mode, debug borders |
| **Stub/omit (v1)** | WebRTC, MSE/EME/DRM, WebGL, WebAudio, notifications, geolocation, plugins, printing, accessibility, spellcheck |

The triage is refined in WP1 from the actual `weblauncher` imports and `browser.js`
call graph.

---

## 6. Milestones and schedule

| Milestone | When (small team) | Deliverable |
|---|---|---|
| M0 | month 3–4 | WPE builds for QNX; renders/inputs in a test app; dependency report |
| M1 | month 6–8 | Stock UI boots in WPE via the shim; display + navigation only |
| M2 | month 12–15 | Core features: tabs, settings, SSL, downloads, input |
| M3 | month 18–24 | Parity pass, performance/memory, packaging; browser beta |
| M4 | month 24–30 | Optional system-wide replacement or release hardening |

Solo estimates: roughly double. The WPE dependency port (WP2) and the shim (WP4) are
the critical path; they can overlap once the C boundary is fixed.

---

## 7. Risks and mitigations

| Risk | Impact | Mitigation |
|---|---|---|
| WPE dependency port (GLib/Cairo/libsoup/ICU) takes longer than planned | Critical path | Start with a minimal WPE build and curl backend; port only what the build requires; time-box each dependency |
| Two C++ runtimes in one process | Crashes, symbol conflicts | C-only boundary; separate SONAMEs; no exceptions/RTTI across; ABI tests |
| `weblauncher` ABI/vtable mismatch | Browser will not start | Use the tree's API headers; symbol/ABI tests; dummy-shim proof in WP1 |
| WPE multi-process model on BB10 | Spawn/sandbox/IPC issues | Disable sandbox; single web process if possible; test early |
| Stock UI depends on BlackBerry CSS/JS extensions | Visual/behavior regressions | Compatibility patch set; parity checklist; keep stock engine fallback |
| Memory/performance on 2 GB devices | OOM/slow | Minimal feature flags; measure RSS at each gate; Q10/Classic profiling |
| No upstream BlackBerry support | Maintenance burden | Pin a WPE LTS; track upstream; document patches |
| Delivery on signed/read-only OS | Cannot replace system lib | App-private `LD_LIBRARY_PATH` first; root bind mount fallback |
| Licensing (platform/UI assets) | Distribution limits | Personal use; document third-party licenses; do not redistribute proprietary layers |

---

## 8. Approval requested

1. **Approve WP1 + WP1b first (≈8–12 weeks total)** — baseline/ABI scope, delivery
   proof, API extraction and the stub `libwebkit.so` that boots the stock UI. This is
   the fastest way to prove the “extract the API and port it” approach.
2. **Approve the WP2 kickoff in parallel** — the first WPE-on-QNX build (GLib, Cairo,
   libepoxy, libwpe, WPE `jsc`). This is the other long pole.
3. **Confirm the lightweight feature set** in §5 (core/degrade/stub) before WP4.
4. **Confirm the delivery model:** app-private engine with stock fallback first,
   system-wide only after G4/G5.
5. **Confirm WPE version:** a stable LTS (e.g. 2.38/2.40) is easier to port than the
   current 2.5x; choose based on the dependency port result.
6. **Resources:** one engineer or a small team; the 18–30 month estimate assumes
   2–3 full-time engineers.

---

## 9. Immediate next steps (first two weeks)

1. Pull `weblauncher` and the 10.3.3 libraries from the phone; hash and symbol-diff
   against the 10.3.1 NDK copies.
2. Produce the `weblauncher` import list and the `browser.js` `webview.*` /
   `webplatform.rpc` compatibility matrix.
3. Prove `LD_LIBRARY_PATH` override with a dummy `libwebkit.so` in the app package.
4. Build a host-side WPE MiniBrowser on macOS/Linux to validate the target feature set
   and API mapping.
5. Start the QNX dependency spike: GLib + Cairo + libepoxy + libwpe + WPE `jsc`.

---

## Appendix A — Evidence

- `WebKit-BB10` @ `ef835e59b`, branch `BB10_2_1`, WebKit 537.35 (mid-2013 snapshot).
- `sys.browser` 10.3.3.16; `browser` asset = `exec weblauncher "$@"`;
  `chrome/browser.js` 671 KB ES5; uses ~170 `webview.*` methods and
  `webplatform.rpc`.
- `libwebkit.so.0.1`: 34 MB, 1,070 dynamic exports, 207k symbols, GCC 4.6.3;
  needs `libwebkitplatform.so.0`, `libssl.so.2`, `libcrypto.so.2`, `libcurl.so.2`,
  `libpps.so.1`, `libscreen.so.1`, `libcpp-ne.so.4`.
- `libwebkitplatform.so.0.1`: 4.1 MB, 4,250 exports; owns network/TLS (curl 7.24,
  OpenSSL 1.0.1i), graphics, fonts, input, PPS.
- NDK 10.3.1.995 has no `BlackBerryPlatform*.h` headers; only the platform binary.
- Upstream removed the BlackBerry port on 2014-01-09 (r161591); no newer BlackBerry
  WebKit source.
- BB10 sysroot has freetype/harfbuzz/ICU 49/SQLite/libxml2/libxslt/curl/OpenSSL but
  lacks GLib/GIO, Cairo/Pixman, libsoup, libepoxy, libwebp.
- WPE is the embedded WebKit port; libwpe + WPE WebKit + a custom QNX backend avoids
  the GTK/desktop stack.

## Appendix B — Suggested WPE minimal build flags

Turn off unless proven necessary: video, audio, WebGL, WebRTC, MSE/EME, DRM,
notifications, geolocation, gamepad, IndexedDB, service workers, workers, plugins,
printing, spellcheck, accessibility, developer mode/inspector.
Turn on: JIT (measure), touch events, CSS variables/grid/flex, TLS via curl/OpenSSL,
fontconfig/freetype/harfbuzz, image codecs.
