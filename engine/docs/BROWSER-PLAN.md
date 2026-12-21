# Browser10 browser plan: WPE + faithful chrome recreation

Goal: a BB10 browser whose UI is a faithful recreation of the stock browser
chrome, written from scratch in modern HTML/CSS/JS, running on WPE only (no
`weblauncher`, no `libwebkit` shim, no `qnx.callExtensionMethod`).

Only two things are reused from the stock browser: **the final look** and **the
PNG assets**. No stock HTML, CSS or JavaScript is carried over.

Reference for the stock UI: `chrome-ui-study.md`.

## Architecture

```
┌──────────────────────── BB10 app process (ours) ──────────────────────┐
│  Screen application window + window group + touch/VKB sessions        │
│                                                                       │
│  chrome view  ── WPE WebView (our HTML/CSS/JS chrome)                 │
│  tabbar view  ── WPE WebView (optional, separate for animations)      │
│  page views   ── WPE WebViews driven by bb10-engine                   │
│                                                                       │
│  bridge: WebKit script message handlers  <->  engine HTTP/WS API      │
└───────────────────────────────────────────────────────────────────────┘
        │ EGL/Screen                          │ 127.0.0.1:8765
        ▼                                     ▼
  WebProcess(es) + NetworkProcess       bb10-engine control API
```

The chrome is a web page like any other; its "native" abilities are limited
to what the app exposes through the message bridge and to the engine API.

## Principles

1. **Full rewrite, stock look.** We write our own HTML, CSS and JavaScript.
   The stock PNG assets and the visual design are the only reused material.
   Every stock screen is recreated by intent, not by copying its markup.
2. **Only WPE.** No BlackBerry WebView extensions. All platform requests go
   through our bridge or the engine API.
3. **App owns the platform.** Windows, touch session, VKB, animations live in
   the app process; the engine renders pages.
4. **Incremental parity.** Every stock screen is tracked in a checklist with a
   status: exact / approximate / missing, verified by side-by-side screenshots.

## Components

### Native shell (small)
- Creates the application window, group, touch session; keeps the app window
  sensitive and page windows insensitive.
- Starts/supervises `bb10-engine`, forwards touch/key events, drives the VKB.
- Hosts the chrome WPE view(s) and exposes the bridge.
- ~1-2k lines of C.

### Chrome front-end (the bulk, all new code)
- `chrome/index.html`: our own semantic DOM (header, content, action bar,
  sheets, menus).
- `chrome/styles/`: our own CSS design system built from measured stock
  values (design units, the 10.3 palette, Slate Pro type scale) and the stock
  PNGs for icons and textured elements.
- `chrome/js/`: ES modules
  - `bridge.js` - message-handler RPC to native (promises, events)
  - `tabs.js` - tab model, one page view per tab
  - `navigation.js` - URL bar, back/forward, progress, security info
  - `actions.js` - action bar, overflow menu, context menu
  - `screens/` - new tab page, bookmarks, history, downloads, settings
  - `keyboard.js` - focus tracking, VKB show/hide
  - `animations.js` - URL-bar collapse, tabbar, peek
- ~10-20k lines of JS.

### Engine bridge (small)
- JS side: `fetch`/WebSocket client for `bb10-engine`.
- Native side: none beyond the engine service itself (the app forwards input).

## Phases

### Phase 0 - visual inventory and design tokens (2-3 weeks)
- Capture every stock screen and state; measure dimensions, colours, fonts,
  icon sizes, transitions (DU9 on Classic).
- Inventory the PNG assets and map each to its use.
- Write the design-token file (spacing, colours, type, shadows, timings) that
  our CSS will use.
- Build the parity checklist from `chrome-ui-study.md`.

### Phase 1 - shell + bridge (3-4 weeks)
- Native shell app with group/touch session/VKB.
- Chrome view in WPE, message-handler bridge, engine client.
- Milestone: chrome page loads, a URL entered in a field opens a page view.

### Phase 2 - core chrome (5-7 weeks)
- Header/title bar, URL field, back/forward/stop/reload, progress, security
  icon.
- Action bar, tabbar view, tab create/switch/close, new-tab page.
- Milestone: usable single- and multi-tab browsing.

### Phase 3 - menus, dialogs, screens (5-7 weeks)
- Overflow menu, context menu, dialogs, settings, bookmarks, history,
  downloads, find-in-page.
- Milestone: stock-parity feature set for daily browsing.

### Phase 4 - input, VKB, animations (3-4 weeks)
- Keyboard focus, VKB show/hide, text selection handles.
- URL-bar collapse, tabbar slide, peek gesture.
- Milestone: feels like the stock browser in the hand.

### Phase 5 - parity, performance, memory (4-6 weeks)
- Side-by-side visual comparison with stock screenshots; fix deltas.
- Startup time, scroll smoothness, RSS budget.
- Milestone: v1 release candidate.

## Key technical decisions

- **Chrome in a WPE view, not native UI.** Keeps the chrome in modern web
  technology and satisfies "only WPE".
- **Our own DOM and CSS.** The stock markup and stylesheets are not used; the
  look is reproduced from measurements and assets.
- **Tabbar as a separate WPE view** so it can slide independently, as stock.
- **Chrome delivery = a private `brochure://` URI scheme** registered with `webkit_web_context_register_uri_scheme`; no TCP port, so other apps cannot read the chrome files.
- **Bridge = WebKit script message handlers** (C API on the app side, a JS
  promise wrapper in the chrome).
- **Animations in the app**, driven by bridge messages: the app moves the
  Screen windows; the chrome only requests them.

## Risks

| Risk | Mitigation |
|---|---|
| Reproducing the look without the stock CSS | Design-token file from measurements + per-screen screenshot diffs |
| Input/VKB ownership across processes | App owns sessions; forward to engine (proven design) |
| Reimplementing 40+ screens is large | Prioritise browsing core; degrade or skip advanced screens |
| Memory on 2 GB device | Minimal views, single shared WebProcess, trimmed assets |
| Animation parity needs window handles | App-side animations on its own windows |

## Immediate next step

Build the "chrome skeleton": our own minimal DOM/CSS matching the stock bottom
bar and content area, a bridge with one method (`loadURL`), and a page view in
the same group. Then grow screen by screen against the parity checklist.
