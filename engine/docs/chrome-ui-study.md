# Stock BB10 browser chrome: UI study

Source: stock `sys.browser` 10.3.3 chrome (`chrome/index.html`, `browser.js`,
`styles/`, `extensions/tabbar/`) and the 179 modules extracted under
`analysis/modules/`. Native side: `weblauncher`, `libwebview.so.2`,
`libwebkit.so`, `libwebkitplatform.so`.

## What the chrome is

The chrome is not native UI. It is a single HTML page (`index.html`, ~35 KB)
running inside a WebKit WebView, styled by `styles/chrome.css` (~700 KB of
CSS, with per-DPI `design-unit-8/9/10/12.css` variants). All chrome state is
JavaScript: the page boots `browser.js` (~672 KB), which registers every
module through the almond loader and then calls `require('iris/startup').begin`.

The native layer only provides:

- the WebView itself (one for chrome, one for the tabbar, one per page),
- window/Screen management (groups, z-order, sensitivity, visibility),
- input (touch, keyboard, VKB) and focus,
- `qnx.callExtensionMethod` - the whole platform contract used by the JS.

There are **149 distinct `webview.*` methods** called from the chrome, plus
`application.*`, `windowAnimations.*`, `windowTouchTracking.*`, `ccl.*`,
`invocation.*`, `download.*`, `pps.*`, `nfc.*`, `safebrowsing.*` and
`webInspector.*`.

## Module architecture (179 modules)

| Group | Count | Examples |
|---|---|---|
| `iris/*` core services | ~60 | `screen`, `sensitivity`, `keyboard.focus`, `tabs/*`, `webview.viewport`, `windowAnimations`, `fullscreen`, `peek`, `hole.punch`, `rotation.helper`, `event`, `settings`, `invocation`, `downloads`, `bookmarks`, `history`, `search` |
| `plugins/screens/*` | ~27 | `tab`, `reader`, `settings*`, `bookmarks`, `history`, `downloads`, `security`, `safebrowsing`, `selectmore`, `add_bookmark`, `edit_bookmark`, `crashpage` |
| `plugins/*` UI bars and menus | ~20 | `navigationbar`, `actionbar`, `tabbar`, `overflowmenu`, `contextmenu`, `dialogs`, `searchbar`, `find_on_page`, `titlebar`, `titlebarwithactions`, `segmentedtitlebar`, `minibar`, `tooltipbar`, `progressindicator`, `pageloadprogressbar`, `toaster`, `woggle` |
| `ui/*` generic widgets | ~12 | list/grid containers, scroll controllers, hover, interaction controller, animation timings |
| `core/lib/*`, `dependencies/*` | ~8 | almond loader, PPS, RPC, invocation, error |

Screens (`plugins/screens/*`) are full-page layers pushed on a stack by
`screen/manager`; sheets (`add_bookmark_homescreen`, `add_search_sheet`,
`edit_bookmark`, `download_save_screen`, `edit_label`) slide over the page.
The tabbar is a **separate WebView** (`extensions/tabbar/index.html`) so it can
animate independently of the chrome.

## The UI subsystems and their native contract

### Windows, z-order and visibility

- `iris/screen` maps a webview id to a native Screen window handle via
  `webview.jsScreenWindowHandle`; without a real handle, window movement
  animations cannot work.
- `iris/fullscreen` and `plugins/dialogs/index` move the chrome with
  `webview.setZOrder(chromeId, n)` and restore `iris.chromeZOrder` afterwards.
- The shell creates the page WebViews with `webview.create(group, 1)` and sets
  their z-order with `webview.setZOrder`.
- `iris/hole.punch` + `window.setDiscardRects` manage the transparent content
  area (the page shows through the chrome hole).

### Focus, sensitivity and touch sessions

- `iris/sensitivity` reads `webview.sensitivity(chromeId)` and calls
  `webview.setSensitivity(id, "SensitivityAlways" | "SensitivityTest" |
  "SensitivityNever")` when menus/dialogs open or close.
- `iris/keyboard.focus` is the central focus manager: on every focus change it
  calls `webview.destroyTouchInputSession(old)` and
  `webview.createTouchInputSession(new)`. This is how the stock platform moves
  touch ownership between chrome and page.
- `plugins/screens/tab` sets page sensitivity explicitly when the page is in
  front.

### Virtual keyboard

- VKB visibility is requested through `webview.setKeyboardVisible(id, bool)`,
  and keyboard focus through `application.setKeyboardFocus`.
- The native platform owns the actual keyboard window and IME; the chrome only
  asks for it.

### Window animations

- `iris/windowAnimations` wraps `windowAnimations.animateWindowLocation`,
  `animateGlobalAlpha`, `animateWindowLocationMultiple`,
  `animateGlobalAlphaMultiple` and `startAnimation`.
- These animate **native Screen windows by handle** (the tabbar slide, peek,
  URL-bar collapse). `windowTouchTracking.*` tracks finger x during the peek
  gesture (`setWindowGroupTrackX`, `setWindowGroupTrackXToAlpha`,
  `jsGetWindowTouchTrackingGroupCurrentDeltaX`).
- The tabbar WebView is moved with these calls; `plugins/tabbar/index` drives
  them.

### Pages and tabs

- `iris/tabs/controller` owns `webview.destroyIfNotRejectedByUser`, `goBack`,
  `goForward`, `reload`, `stop`.
- `iris/tabs/webview` wraps creation/settings for a page.
- `iris/tabs/webpage` tracks URL/title/progress/events.
- `iris/tabs/session` restores the session across launches.
- `iris/webview.viewport` is the geometry authority: it compares the requested
  rect with `webview.viewport` and calls `webview.setGeometry(id, x, y, w, h)`
  only when they differ; `PropertyViewportEvent` feeds the result back.

### Context menu, dialogs and find-in-page

- `plugins/contextmenu/index` shows the native-assisted context menu and calls
  `webview.notifyContextMenuCancelled`.
- `plugins/dialogs/index` renders dialogs in chrome DOM and raises the chrome
  z-order while a dialog is up.
- `plugins/find_on_page/index` drives the find UI.

## What this means for a replacement app

To reuse this chrome unchanged, an app must provide the native contract it
actually calls (149 `webview.*` methods plus the auxiliary namespaces). The
critical subset for a usable browser:

1. Page lifecycle: `create`, `destroy`, `loadURL`, `reload`, `stop`,
   `goBack`, `goForward`, `getHistoryList`, `setHistoryPosition`.
2. Geometry/visibility: `setGeometry`, `setVisible`, `viewport`,
   `setZOrder`, `setSensitivity`, plus real `jsScreenWindowHandle` for
   animations.
3. Events: `Created`, `Destroyed`, `Focus`, `LocationChange`,
   `Property*Event`, `DocumentLoad*`, `JavaScriptResult`.
4. Input: `createTouchInputSession`, `destroyTouchInputSession`,
   `setKeyboardVisible`, `setCanFocusOffscreen`, and a working VKB/IME.
5. Window animation: `windowAnimations.*` and `windowTouchTracking.*`.
6. Optional/degraded: fade-color window, text selection, SSL dialogs,
   downloads, reader, TTS, WebRTC.

Our `bb10-engine` already implements the page-side subset (see
`engine-service.cpp`); the remaining gap is exactly the platform-owned input,
VKB and animation services described above.

## Native layer (REA decompilation + symbol inventory)

Symbols in the stock libraries that implement the chrome/platform contract
(decompiled with REA/Hopper where noted):

### `libwebkitplatform.so.0.1`

| Function | Finding |
|---|---|
| `Graphics::eglDisplay()` | returns a cached handle set by `Graphics::initialize()`, which calls `eglGetDisplay(EGL_DEFAULT_DISPLAY)` and exits if it fails |
| `ScreenContext::createTouchInputSession()` | `screen_create_session_type(ctx, SCREEN_EVENT_MTOUCH_TOUCH)`, `screen_set_session_property_iv(session, ZORDER, -1)`, `screen_flush_context` |
| `ScreenContext::keyboardFocusedWindow()` | returns the ScreenContext's current keyboard target field |
| `Window::setKeyboardSessionProperty(int, int)` | `screen_set_session_property_iv` on the keyboard session + `ScreenContext::flush` |
| `Window::setSensitivity(SensitivityType)` | maps the type to Screen sensitivity bits and mirrors them onto the pointer/joystick sessions |
| `Window::setZOrder(int)` | sets `SCREEN_PROPERTY_ZORDER` and the pointer/joystick session z-orders |
| `Window::setVisible(bool)` | sets `SCREEN_PROPERTY_VISIBLE` |
| `NavigatorHandler::setKeyboardTracking(bool)` | tells the navigator to send keyboard open/close/position events |

### `libwebkit.so.0.1`

UI-relevant exported methods include `WebPage::keyEvent`, `WebPage::suspendAnimations`,
`resumeAnimations`, `zoomAnimationFinished`, `convertToWindowCoordinates`,
`handleAccessibilityKeyboardEvent`, `WebPageCompositor::setChildWindowPlacement`,
and `WebSettings::setShouldRenderAnimationsOnScrollOrZoom`.

### `libwebview.so.2`

Imports the whole `BlackBerry::WebKit` UI surface from `libwebkit` (401
symbols), which is why it is the ABI consumer of the WebPage/WebSettings/
BackingStore/WebPageCompositor classes.

### `weblauncher`

Stripped binary; Hopper shows no UI-meaningful procedure names, so it must be
studied through string references (`webview.*`, `windowAnimations.*`,
`TabBar`, `virtualkeyboard`) rather than symbol names.
