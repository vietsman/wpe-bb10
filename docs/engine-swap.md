# Replacing the renderer under the stock BB10 browser shell

Status: **Gate 0 passes** on the Classic — the stock shell boots with
`bridge.js`, page views are engine views with shim ids starting at 100000, and
sync calls plus the event stream work. The page is still headless; Gate 1
(Screen embedding and touch) is next. Target: 10.3.3 (3216), Q10 / Classic.

The service API, event payloads and deployment are documented in
[`engine/docs/headless-service.md`](../engine/docs/headless-service.md).

## What the `.bar` actually contains

`sys.browser` is a `Qnx/WebKit` app:

- `native/browser` is a two-line shell script: `exec weblauncher "$@"`.
- `native/chrome/` is the whole browser UI: `index.html`, `browser.js`, styles, locales, assets.
- `browser.js` is a single 671 KB AMD bundle with **178 modules**, including **88 `iris/*` modules**
  and every `plugins/*` screen. Nothing of the shell lives in the engine.
- `resources.rx` is a Qt resource blob of assets, addressed by absolute app paths.
- The engine (WebKit 537) and `weblauncher` are system binaries, not in the bar.

So the shell talks to the engine through one narrow contract, and that contract is the only thing a
new engine has to satisfy.

## The contract (extracted from browser.js)

Two globals, provided by the host and used by the shell:

1. `qnx.callExtensionMethod(name, ...args)` — synchronous JS -> native.
   **242 distinct methods**, of which **163 are `webview.*`**. About 100 methods have their return
   value consumed (`webview.create`, `viewport`, `applicationWindowGroup`, `getHistoryList`, ...).
2. `wp.core.events` — a JS event bus (`on/once/emit`). Native events are injected as
   `wp.core.events.emit("PropertyTitleEvent", [webviewId, value], true)`.

The shell itself enables what it wants:

```js
webview.setPropertyChangedEventsEnabled(id, JSON.stringify([...]))
webview.setWebEventsEnabled(id, JSON.stringify([...]))
```

Property events (12): `CanGoBack CanGoForward CurrentContext Favicon FileSystemAPISandboxed
LoadProgress Location ScreenReaderEnabled SecurityInfo Title Viewport Visible`.

Web events (55): `DocumentLoadCommitted/Finished/Failed LocationChange/LocationChanging
NavigationRequestedEvent NetworkError SSLHandshakingFailed OpenWindow CloseWindow Focus Destroyed
ContentRendered ChooseFile DialogRequested FindString Download* ContextMenu* Notification*
GeolocationPermissionRequest UserMediaRequest FullScreen* Shutter* ...`.

Window model, also in the shell:

- chrome view: `iris.chromeId = 1`, z-order 3, `SensitivityTest`, white.
- page views: `webview.create(group, 1)`, z-order 1, background `0xFFFFFFFF`.
- the content hole is made with `window.setDiscardRects(chromeHandle, x, y, w, h)`.
- the group name comes from `webview.applicationWindowGroup(1)` and is passed to `create`.
- touch routing is Screen's: the chrome is `SCREEN_SENSITIVITY_TEST` and fully transparent in the
  hole, so touches in the content area go to the page window directly.

That last point matters: we do not need to forward touches through JS.

## Architecture

```
+-------------------------------------------------------------+
| weblauncher (stock, unchanged)                              |
|   chrome WebView id=1, z=3, SensitivityTest                |
|   index.html -> bridge.js -> browser.js                     |
+---------------------------+---------------------------------+
                            |  bridge.js replaces qnx
                            |  sync HTTP (control) + WebSocket (events)
+---------------------------v---------------------------------+
| bb10-engine (new process, bb10-cxx20)                       |
|   WPE WebKit, one page view per tab                         |
|   headless now; Screen window in the chrome group later     |
+-------------------------------------------------------------+
```

Why keep `weblauncher` for the shell:

- the UI renders byte-identically (same CSS quirks, same fonts, same touch behaviour);
- all BB10 services stay available (invocation, downloads, PPS, dialogs, NFC, certificates,
  notifications, clipboard, VKB);
- only page webviews move to the new engine, so the blast radius is the content area;
- the old engine remains only as the widget toolkit for local trusted HTML, never for web pages.

The engine is a separate process because WPE is C++20/libc++ and `weblauncher`/libwebview are
GCC/libstdc++; nothing may cross that boundary except bytes. Same rule as the other ports.

### The shim (`bridge.js`)

Loaded before `browser.js` from `index.html`:

1. keep the original `qnx.callExtensionMethod`;
2. allocate page ids from a high range, so id-bearing calls can be routed by scanning arguments;
3. `webview.create` -> engine `create(group, type)`, return our id;
4. every method that mentions a page id -> engine;
5. everything else (chrome id 1, `application.*`, `pps.*`, `download.*`, `invocation.*`, ...) ->
   the original native method;
6. engine events arrive on a WebSocket and are injected into `window.wp.core.events`;
7. engine address/token comes from `application.getenv("BB10BROWSER_ENGINE")`, set by the
   `browser` script that starts the engine.

`webview.eventNames(1)` is answered by the shim with the merged list.

The whole-page wallpaper is unchanged: the chrome still punches the hole and paints its bars.

### The engine (`bb10-engine`)

WPE WebKit with a QNX embedder:

- UI process: libwpe + one view per tab; page windows are embedded Screen windows that join the
  chrome group (`SCREEN_PROPERTY_GROUP`), geometry from `webview.setGeometry`, z-order 1,
  `SCREEN_SENSITIVITY_ALWAYS` while focused;
- WebProcess: modern WebKit, software frames first (shared memory via `shm_open`), GPU buffer
  sharing later if QNX allows it;
- network process: libsoup3 + GnuTLS + a bundled CA file;
- mapping: `WebKitWebView` signals -> the property/web events above; `webview.*` methods ->
  WPE calls; Screen touch/key events -> `wpe_view_backend_dispatch_*`.

## Engine choice

| Engine | Verdict |
|---|---|
| **WebKit WPE** | only realistic option: open source, embeddable through EGL/GLES2, modern JS/CSS, same lineage as the shell expects |
| Chromium / CEF | 100+ MB, Linux/Android assumptions, no armv7 QNX 6.6 port |
| Gecko / Servo | no QNX target, larger port than the browser itself |
| Ultralight | closed, prebuilt armhf only (BB10 is softfp) |
| remote render (server Chromium + frames) | a different product; not offline |

## Port risks, in order

1. **Frames across processes.** QNX 6.6 has no dmabuf. Start with WPE's shared-memory/software
   path and a CPU blit into the Screen buffer; measure before designing a GPU path.
2. **OS gaps.** WebKit assumes Linux in places: `eventfd`, `memfd`, `epoll`, `/proc` layout,
   `signalfd`, process spawning. The bb10-cxx20 runtime covers libc gaps; the rest are patches.
   `shm_open` exists, which is the important one.
3. **Dependencies.** glib, libsoup3, ICU (≥70), Cairo/pixman, fontconfig, harfbuzz, freetype (SDK
   has 0.9.17, too old), libpng, JPEG, libwpe + backend. The SDK already has EGL/GLES2, Screen,
   bps, SQLite, zlib, OpenSSL, fontconfig, freetype, ICU 49, libwebview.
4. **JIT.** JSC's JIT needs executable mappings; verify an unsigned system app gets them on 10.3.3.
   If not, LLInt only — measure.
5. **32-bit memory.** WebProcess + UI + network process share a 2 GB address space; cap the JSC heap
   and disable features (video, WebRTC, spellcheck) from the start.
6. **Media.** No GStreamer in v1; `<video>` shows a poster/error. Add later if the port is viable.
7. **VKB and input methods.** The engine must request the virtual keyboard and route IME
   composition; the shell has handlers (`KeyboardRequestedEvent`, `setKeyboardVisible`) but they
   were written for libwebview.

## Gates

| Gate | Pass condition |
|---|---|
| 0 shell hijack | repacked bar with `bridge.js` + a stub engine: chrome boots, `webview.create` returns a shim id, sync call and event both work, no native page view appears |
| 1 engine on screen | WPE renders a local page into a Screen window in the chrome group; hole, z-order and touch all correct on the Q10 |
| 2 core webview | load, history, title/url/progress, geometry, rotate, find, JS dialogs: a site can be browsed |
| 3 fidelity | VKB, context menu, downloads, file chooser, TLS/security UI, popups, zoom |
| 4 performance | scrolling/typing measured on Q10 and Classic; decide on a GPU frame path |

## Open decisions

- engine line: WPE 2.48.x (C++20, libsoup3) or an older 2.38 if the dependency port stalls;
- shell host: stock `weblauncher` (recommended) or a new host on libwebview;
- v1 scope: text/web apps only (no video, no WebRTC, no plugins).
