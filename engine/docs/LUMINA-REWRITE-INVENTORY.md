# Lumina rewrite inventory (stock app as baseline)

Purpose: list everything that can go wrong because the Lumina chrome is a
rewrite, judged against the stock BB10 Browser (`sys.browser` 10.3.3).  Each
item records the stock behaviour, the risk, and its status.

Status values: **fixed**, **mitigated**, **accepted**, **blocked** (needs a
clean device or user action), **open**.

## 0. Architecture update: UI rendered by WPE

The UI is no longer rendered by the stock WebKit chrome WebView.  The product
is the Cascadia host app (`engine/lumina-host`): a Cascades process that starts
the bundled WPE engine and hands it the window group.  Both the chrome UI and
the pages are WPE views, so the UI may use modern HTML/CSS/JS (WPE 2.54).
No stock WebKit is loaded in the app.

| # | Item | Status |
|---|---|---|
| 0-1 | Host is a Cascades ELF app, not `weblauncher` | **fixed** (`lumina-host`, entry `lumina`) |
| 0-2 | All pixels from WPE (UI view + page views) | **fixed**: UI view created by the engine from `LUMINA_UI_FILE` |
| 0-3 | UI file loaded with the right MIME type | **fixed**: `load_html` with a file base URI (a `file://` URL rendered as plain text) |
| 0-4 | UI view above the Cascades window | **fixed**: UI z=1; pages z=2 |
| 0-5 | Page views above the UI in the content area | **fixed**: pages are 720x636 at y=0 |
| 0-6 | Engine started by the host as the app uid | **fixed** |
| 0-7 | Engine exits with the host | **fixed**: parent-PID watchdog |
| 0-8 | Single host instance | **fixed**: `fcntl` lock in the app data dir (not `/dev/shmem`, which does not support record locks) |
| 0-9 | Icons/assets available to the UI | **fixed**: `assets/` copied beside the UI |
| 0-10 | Modern JS allowed | **fixed**: UI runs in WPE; ES2020+ is available |
| 0-11 | UI to engine transport | **fixed**: native script-message bridge with reply (no loopback HTTP); HTTP/WS kept as a fallback for a non-WPE chrome host |
| 0-12 | Engine to UI events | **fixed**: events are evaluated into `window.LuminaEvents.dispatch()` for the host UI view (WebSocket kept as fallback) |
| 0-13 | Cascades window covering the WPE UI | **fixed**: the host reads `Window::handle()` and sets the Cascades window z-order to 0; UI z=10, pages z=11 |
| 0-14 | Inspecting Cascades windows | a second Screen application context sees 0 windows; use `bb::cascades::Window::handle()` instead |
| 0-15 | Black panel with a loaded UI | **fixed**: the page stalled in `loading` on a hung subresource fetch, so WPE painted one early frame. The UI is now inlined into one HTML (JS, CSS, icons) with no subresource requests |
| 0-16 | NetworkProcess hangs on subresources | **mitigated**: avoid subresource loads from the UI; pages still use the network normally |

## A. Chrome WebView startup and windowing (legacy stock-chrome host)

| # | Item | Stock behaviour | Status |
|---|---|---|---|
| A1 | Chrome WebView configuration | `iris/startup` sets geometry, pixel ratio, z-order 3, sensitivity TEST, visibility, touch session, disk cache, dialog events, layer-tiler prefill | **fixed** (1.0.0.140) |
| A2 | Native handshake timing | Startup runs after `window load` and tier-1 jobs | **fixed**: geometry re-applied at 1 s and 3 s; verified `viewport=720x720 z=3` |
| A3 | Application window visibility | `applicationWindow.setVisible` after two `webkitRequestAnimationFrame`s | **fixed** |
| A4 | System font and locale | `document.body` font family/size/lang from `iris/application` | **fixed** (1.0.0.144) |
| A5 | Chrome geometry on rotation/resize | `iris/rotation.helper.addWebview` | **fixed**: resize listener re-applies chrome geometry (1.0.0.144) |
| A6 | Design-unit stylesheet | `document.write` of `design-unit-<bucket>.css`; Classic bucket = 8 | **accepted**: our CSS is fixed px tuned for 720x720.  Other resolutions are not scaled. |
| A7 | Page-area transparency | `#screen-area` starts opaque and loses `background` when the first page is ready | **accepted**: our body is transparent from the start; needs visual check |
| A8 | Chrome WebView background | White (`16777215`) | **accepted**: same value; our dark DOM covers it |
| A9 | Active state | `setActive(1,false)` then active on the app-active event | **mitigated**: set active after handshake |

## B. Engine page integration

| # | Item | Stock behaviour | Status |
|---|---|---|---|
| B1 | Page window geometry | Shell sets page viewport through `iris/webview.viewport` | **accepted**: we use the real `setGeometry` origin, height = screen − 84 px bar |
| B2 | Page height vs stock | Stock page area measured 720x690 in earlier tests | **accepted**: we keep the page above our 84 px bar; no content is hidden under it |
| B3 | Visibility lifecycle | Native view manager | **fixed**: one tab per view; hidden tabs get `setVisible(false)` |
| B4 | Overlay input isolation | Native tabbar window covers the page | **fixed** (1.0.0.144): engine page hidden while the tab switcher is open |
| B5 | Navbar touches leaking to page | N/A (native) | **fixed**: engine rejects touches at `y >= view height` |
| B6 | Stale views after shell restart | Native process owns views | **fixed**: `reset` at boot |
| B7 | Double input paths (view session + interposer) | N/A | **mitigated**: only the visible view accepts forwarded input |
| B8 | Popups | Native child WebView | **mitigated**: `create` URL is captured and loaded into the shell-created view; popup UI not verified |
| B9 | VKB | Native keyboard session | **mitigated**: focus script + `V 1/V 0` to the app-side interposer; not verified on device |

## C. Process, memory and lifecycle

| # | Item | Stock behaviour | Status |
|---|---|---|---|
| C1 | One app instance | Launcher-managed | **fixed**: pid singleton in the entry wrapper |
| C2 | Engine lifetime | N/A | **fixed**: parent-PID watchdog |
| C3 | WebProcess model | One process per app | **fixed**: one shared WebProcess is the default |
| C4 | Simultaneous navigations | N/A | **fixed**: serialized |
| C5 | Automatic WebProcess restart | N/A | **mitigated**: disabled by default (`BB10_ENGINE_AUTO_RESTART=1` to enable) |
| C6 | Low memory | System memory monitor | **mitigated**: engine refuses create/load under 128 MB free; 3-view cap |
| C6 | Runtime page-in from eMMC | N/A | **mitigated**: runtime staged in `/dev/shmem`; a kernel `vm_pageio` fault still occurred once |
| C7 | Installer conflicts | N/A | **mitigated**: unique job files, bounded wait, stale jobs cleared manually |

## D. Chrome UI behaviour (our DOM vs stock)

| # | Item | Stock behaviour | Status |
|---|---|---|---|
| D1 | URL bar focus/select/enter | Select on focus, navigate on enter, blur | **fixed** |
| D2 | Location updates while typing | Does not overwrite the field | **fixed**: edit tracking |
| D3 | Back/forward state | Buttons enabled from events | **fixed**: `PropertyCanGoBack/ForwardEvent` |
| D4 | Stop button | Shown while loading | **fixed** |
| D5 | Progress | Native progress event | **fixed**: `PropertyLoadProgressEvent` |
| D6 | Tab counter and switcher | Separate tabbar WebView with cards | **accepted**: DOM tab grid instead of a second WebView |
| D7 | Overflow menu | Native action menu | **mitigated**: DOM menu with new tab, reload, forward, close, tabs |
| D8 | Context menu / dialogs / downloads / find / TLS UI | Native UI | **mitigated**: engine emits stock-shaped events; UI wiring is minimal |
| D9 | Security icon | Lock/ warning states | **open**: UI does not render it yet |
| D10 | Share/invoke/reader/bookmarks/history/settings | Native + JS shell | **open**: not implemented in the rewrite |

## E. Compatibility and packaging

| # | Item | Stock behaviour | Status |
|---|---|---|---|
| E1 | ES5 only (WebKit 537) | Shell is ES5 | **fixed**: audited; no ES6 syntax in `js/` |
| E2 | Asset paths | `chrome/assets/...` | **fixed**: CSS uses `assets/...` after inlining |
| E3 | External scripts execute | `browser.js` at chrome root | **fixed**: `chrome.js` generated at the root; verified all modules execute |
| E4 | `resources.rx` present | Shipped by stock | **fixed**: copied into the package |
| E5 | JSON event encoding | Native webEvent parses strings | **fixed**: engine values passed through; `Created` stringified |
| E6 | Reconnect loop | N/A | **fixed**: exponential backoff |
| E7 | Sync XHR on UI thread | N/A | **accepted**: required for synchronous return values; calls bounded by engine availability |
| E8 | Self-contained runtime | N/A | **fixed**: engine, WPE, ICU, CA, fonts inside the bar |
| E9 | Host port per device | N/A | **fixed**: 18765 root, 18766 wireless, 18767 webkit |

## F. Performance policy for low-spec devices

The chrome runs in the phone's stock WebKit 537, which predates ES6. "Modern"
therefore means modern structure and performance technique, not modern
syntax: ES5 strict-mode modules, semantic HTML5, CSS3 transforms.

| # | Item | Status |
|---|---|---|
| F1 | ES6+ syntax (`let`, arrows, `Promise`, modules) | **rejected**: WebKit 537 cannot parse it; would leave a blank chrome |
| F2 | GPU-friendly animation | **fixed**: tab overlay slides with `translate3d`, `backface-visibility` |
| F3 | No layout-triggering animation | **fixed**: progress bar uses `scaleX`, overlays animate transform only |
| F4 | Batched DOM updates | **fixed**: `refresh()` is coalesced on the prefixed `requestAnimationFrame` |
| F5 | Tab grid rebuild cost | **fixed**: signature check + `DocumentFragment`, one replace |
| F6 | Expensive CSS effects | **fixed**: removed the menu `box-shadow` for the Adreno 225 |
| F7 | Passive input listeners | **accepted**: chrome does not `preventDefault` on its own touches |
| F8 | CSS flexbox | **accepted**: `-webkit-box` is used; it is the supported flex model |

## G. Architecture-level differences (not bugs)

- Two WebKit stacks (stock chrome + WPE) and two ICU datasets (~17 MB + ~30 MB).
- The engine runs as the app uid inside the app budget, not root.
- The chrome UI is our DOM, not `browser.js`.

## Verification needed

Visual confirmation on a clean device: A7, B1, B2, B8, B9, D8, D9.
