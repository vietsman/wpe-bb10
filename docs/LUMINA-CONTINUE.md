# Lumina continuation hand-off

Last updated: 2026-12-16.  Purpose: continue the Android port of the BB10 browser
chrome ("Lumina") after a context compaction without repeating the dead ends.

Read first: this file + `android/lumina/README.md` +
`docs/navigate-control-screenshot.md`.

---

## 1. Product goal

The user asked for the BlackBerry 10 Browser chrome on Android, targeting
**LineageOS 19.1** (Android 12L, API 32), using the **system stock WebView** -
the same engine LineageOS's default browser uses.  Only the chrome/UI needs to
look and behave like BB10; the engine/backend is not the focus.

Decisions the user confirmed:

- Reuse the stock BB10 HTML chrome (its CSS/DOM), but **do not** keep BB10's
  `browser.js` or emulate BB10 APIs.  So: **stock CSS/DOM + our own JS**.
- Target screen: 720x720 px, 3.5", like the Classic.
- Scope: browsing UI (URL bar, tabs, menus, tabbar) plus settings/history/
  bookmarks with real data; replace what BB10 chrome does not cover with
  LineageOS-stock-like elements.
- App name **Lumina**, package under the user's domain `brewberry.ca`:
  `ca.brewberry.lumina`.

The BB10-side Browser 2026 project is parked.  See section 8 for its state.

---

## 2. Where everything is

```
android/lumina/                          Android project (the active work)
  app/src/main/
    java/ca/brewberry/lumina/
      LuminaActivity.java               activity, chrome WebView, asset serving
      LuminaBridge.java                 window.Lumina API + page WebViews + events
    assets/chrome/                      stock BB10 chrome assets
      index.html                        stock DOM, head replaced (see below)
      chrome.js                         OUR chrome controller (replaces browser.js)
      styles/chrome.css                 stock styles
      styles/design-unit-8.css          stock Classic design units (loaded statically)
      assets/                           stock icons/images (reused for our icons)
      extensions/tabbar/                stock tabbar page (not yet used by Lumina)
      browser.js                        stock shell, present but NOT loaded
      lumina-shim.js                    from the abandoned shim approach, NOT loaded
    res/layout/activity_main.xml         FrameLayout: page_container below chrome WebView
    res/drawable/app_icon.png           BB10 browser icon (user asked to reuse it)

docs/navigate-control-screenshot.md      device control/screenshot playbook
docs/LUMINA-CONTINUE.md                  this file
```

No AndroidX is used.  Pure framework Java + `org.json`.

---

## 3. Architecture as implemented

```
LuminaActivity (theme fullscreen, no action bar)
  FrameLayout root
    ├── FrameLayout page_container   (one android.webkit.WebView per tab)
    └── WebView chrome               (stock index.html + chrome.css + chrome.js)
```

- The chrome page is served from app assets under the fake HTTPS origin
  `https://lumina.brewberry.ca/chrome/...` by `AssetClient.shouldInterceptRequest`
  (manual implementation of WebViewAssetLoader, no AndroidX).  This gives
  localStorage/XHR a normal origin.  The asset stream is handed to WebView and
  **must not be closed** by us (closing it crashed the renderer earlier).
- `chrome.js` is our own controller, loaded from `index.html`.  It uses
  `window.Lumina` (a `@JavascriptInterface`-exposed `LuminaBridge` instance).
- Page WebViews are real Android WebViews stacked in `page_container`.
  `selectTab` brings the active one to front; overlays call
  `setOverlayVisible(true)` which brings the chrome WebView to front.
- The chrome viewport meta is `width=720` so on the 720x720 panel one CSS px
  equals one device px (design-unit-8 layout).
- The action bar occupies the bottom 80 px; `chrome.js` lays the page out as
  `0,0,width,height-actionBarHeight` via `Lumina.setGeometry`.

### `window.Lumina` API (LuminaBridge.java)

| Method | Purpose |
|---|---|
| `int createTab()` | create hidden page WebView, returns id |
| `closeTab(int)` / `selectTab(int)` | tab lifecycle |
| `loadUrl(int, url)` | normalize (host -> http, text -> Google) and load |
| `goBack/goForward/reload/stop(int)` | navigation |
| `setGeometry(int x,y,w,h)` / `getViewport(int)` | page placement |
| `setPageVisible(int, boolean)` | hide empty tab behind start page |
| `setOverlayVisible(boolean)` | raise chrome for menus/dialogs |
| `setUrlFieldFocused(boolean)` | request focus only (never reorders views) |
| `showKeyboard(boolean)` | IME |
| `dialogResponse(int handle, boolean ok, String text)` | JS dialogs |
| `contextMenuResponse(String action)` | menu actions |
| `getPlatformInfo()` / `log(String)` | diagnostics |

Events flow back through `window.LuminaEvents.dispatch(name, json)` with names
`pageStarted`, `pageCommitted`, `pageFinished`, `pageFailed`, `urlChanged`,
`titleChanged`, `progress`, `tabClosed`, `tabSelected`, `contextMenu`,
`dialog`, `download`, `openWindow`.

### chrome.js features

- Tabs (create/switch/close) + BB10-styled tab overlay (our own, not the stock
  tabbar page).
- URL bar: host-only display when not editing, full text while editing,
  Enter loads, back/reload/stop.
- Overflow menu built with stock `.overflow-menu` markup and stock icons.
- Context menu built with stock context-menu classes; actions sent back.
- JS alert/confirm/prompt dialog in the stock dialog DOM.
- Start page for empty tabs: BB10 browser icon + Bookmarks/History/Settings
  rows with stock icons (not yet the stock tile grid).
- Find-on-page hooks.

---

## 4. Reference material

`reference-design/` at the repository root holds captures from the phones (720x720),
taken on **bb10wireless** on 2026-12-16:

- `bb10-browsing.png` - stock browsing screen.
- `bb10-tab-menu-1-tab.png` - tab menu with one open tab.
- `bb10-tab-menu-0-tabs.png` - tab menu with no open tabs: five option rows
  (Home Page, Bookmarks, History, Private Browsing, New Tab), bottom aligned.
- `bb10-overflow-menu-0-tabs.png` - overflow panel, 0 tabs (see 7.2).
- `bb10-overflow-menu-1-tab-from-top.png`,
  `bb10-overflow-menu-1-tab-from-bottom.png` - overflow with one tab, menu
  scrolled to its top / bottom.
- `bb10-editing.png` - editing bar: field x 13..610, circle-x clear at
  x 554..585, cancel at x 657..687 (measured; see 7.06).
- `old-capture-1.png`, `old-capture-2.png` - earlier captures with misleading
  names; kept only for completeness.

Read reference images only for a visual comparison (images are expensive).

---

## 5. Build, install, test

```sh
cd android/lumina
# SDK path is in local.properties (sdk.dir=/Users/alex/Library/Android/sdk)
GRADLE=/Users/alex/.gradle/wrapper/dists/gradle-9.8.1-bin/a2l6ltp3k1vth6lwipzm5p2jp/gradle-9.8.1/bin/gradle
$GRADLE --no-daemon -q :app:assembleDebug
adb install -r app/build/outputs/apk/debug/app-debug.apk
adb shell am force-stop ca.brewberry.lumina
adb logcat -c
adb shell am start -n ca.brewberry.lumina/.LuminaActivity
adb logcat -d | grep -E "LuminaChrome|LuminaBridge|AndroidRuntime|FATAL"
```

Toolchain facts: Gradle 9.8.1 (cached dist, no wrapper in repo), AGP 9.5.3,
compileSdk 36, minSdk 23, targetSdk 32, Java 25, no AndroidX.

Emulator: the user runs their own AVD (720x720, density 280, API 32,
`emulator-5554`).  Do not start or stop it without being asked; check
`adb devices` first.  `adb shell input tap/text/keyevent` drives it.

Verification shortcuts used so far:

- Tap URL bar `(360, 680)`, type, Enter; check logcat for
  `LuminaBridge: loadUrl id=... url=...`.
- `chrome.js` logs UI transitions through `Lumina.log` (e.g.
  `overflow menu open`, `tabs overlay open`).
- `adb shell uiautomator dump /sdcard/window.xml` shows the view tree.

---

## 6. Known pitfalls (hit and fixed, do not repeat)

- The find-on-page bar focuses its input, which opens the IME and swallows
  bottom-bar taps; its cancel button now blurs the input and hides the
  keyboard.
- On bb10wireless, `pathtrust` accepted a plain absolute path
  (`/proc/boot/pathtrust /tmp/tool`); the `!/tmp/tool` form was rejected with
  "Operation not permitted".  Try the plain path first.

- `onReceivedTitle` is a **WebChromeClient** method, not WebViewClient
  (compile error otherwise).
- Do not close the `InputStream` returned in a `WebResourceResponse`; WebView
  owns it.  Closing it crashed the renderer.
- `@JavascriptInterface` calls run on a background thread: UI work must be
  posted and waited for when a synchronous result is needed (see
  `runOnUiAndWait`).
- Bringing the chrome WebView to front on URL-field focus swallowed page
  touches; only overlays should reorder views.
- `about:blank` fires `onPageStarted`; keep the start page visible for it.
- The IME covers the bottom bar; taps near y=680 can hit the keyboard.
- Host port forwards can silently point at another device; always replace the
  forward for the exact host/port.
- The stock `browser.js` requires the BB10 `qnx` contract - do not reload it
  into a page that has no shim.

---

## 7. What remains

Done since the last hand-off (2026-12-16):

1. ~~SQLite data layer~~ - `LuminaStore.java` (bookmarks, history, settings),
   exposed through `LuminaBridge` (`getStartPageData`, `getBookmarks`,
   `addBookmark`, `removeBookmark`, `isBookmarked`, `getHistory`,
   `deleteHistoryEntry`, `clearHistory`, `getSettings`, `setSetting`,
   `recordVisit`).  Page loads are recorded natively in
   `PageClient.onPageFinished` (http/https only, 5 s de-dupe, respects the
   `save_history` setting).
2. ~~Start page tile grid~~ - stock grid markup in chrome.js, 234 px Classic
   tiles, 3 columns, defaults to the frecent list when there are no bookmarks.
3. ~~Tabbar panel~~ - rebuilt from the stock tabbar design: Home Page,
   Bookmarks, History, Private Browsing, New Tab rows plus the open-tab list
   with thumbnails and close buttons.  Matched to the phone captures: 592 px
   wide (the page shows in the right strip), 96 px rows, 72 px icons, 32 px
   labels, rows centred vertically, selected tab row in #0092CC with the
   "New Tab Page" label.  Rows are Bookmarks (K), History (H), Private
   Browsing and New Tab (W): the shortcut letters are rendered as UI hints
   only, like the stock panel, and are not wired to key events.  The stock
   "Home Page" row is omitted (the BB10 Browser on the reference device does
   not show it).  Icons use `background-size: contain` so non-square stock
   assets (the 82x31 glasses) are not distorted - important because the app
   runs on several screen densities.  The panel stops above the action bar
   (bottom: 80px) and leaves the tab button visible at the right of the bar
   while open, like BB10; the strip to the right of the panel closes it, and
   outside taps close the overflow menu (the stock `#overflow-close-area`
   behaviour from browser.js).  While a menu is revealed the browsing
   content slides sideways exactly like BB10: `Lumina.setPageOffset` animates
   every page WebView (592 px right under the tab menu, 448 px left under the
   overflow) and the start page gets the same CSS transform.  The whole
   `#navigationbar` slides too (the person asked for the address bar to move
   as one unit); the overflow button is hidden while the tab menu is open.
4. ~~URL editing state + progress~~ - back/tabs/overflow contract, cancel
   button, `#lumina-progress` bar driven by the `progress` events.  Rewritten
   as an own state machine (see 7.06): clear icon (stock circle-x, only while
   there is text), cancel, keyboard, 30-design-unit field font, touch/drag on
   the page cancels editing and minimizes the bar, and a gesture that
   minimizes the bar is forwarded into the page (`forwardTouch`).  The action
   bar also follows the scroll direction (scroll up reveals, scroll down
   hides; `scrollUp`/`scrollDown` events).
5. ~~Settings/history/bookmarks screens~~ - all real, with delete, clear,
   search-engine cycling, homepage prompt, remember-history toggle.

6. ~~Private browsing~~ - the tabbar row exists and opens a tab whose loads
   are not written to history (`createPrivateTab`).  Cookies/cache are
   cleared when the last tab is closed; with other tabs open the shared
   WebView cookie jar remains (best effort, documented).

Still open:

- Popup / new-window UI beyond the engine event.
- Favicon in the URL bar.
- Downloads screen (downloads work, no list UI).
- A proper capture of the stock start page and tabbar from bb10wireless for a
  final visual pass.

Progress-bar, editing-state and screen behaviour were verified on the
720x720 API 32 emulator with taps and logcat traces.

## 7.0 Page scrolling and the minimized address bar

Fixed 2026-12-16.  The page WebView is 690px tall (720 - the stock 30px
`#mini-bar`), matching BB10: content ends at the *minimized* address bar, not
at the expanded action bar.  The expanded 80px action bar overlays the page
bottom.

Stacking (this was the scroll bug): `page_container` is a full-screen sibling
of the chrome WebView in the root FrameLayout, so `bringToFront()` on a page
WebView only reorders it inside its own container and can never lift it above
the chrome.  `LuminaBridge.restoreContentFront()` now brings `page_container`
to the front when a page is visible and no overlay is open, and the chrome
otherwise.  Evidence that it works: no `LuminaBridge: touch` lines while
dragging on a page, and `LuminaBridge: page scroll y=...` rises during a swipe.

The action bar has two states, like BB10:
- Expanded (80px): chrome in front.  The bar follows the scroll direction:
  the page WebView's scroll listener dispatches `scrollUp`/`scrollDown`
  (30 design units of accumulated movement) and the bar slides in on scroll
  up (swipe down) and out on scroll down (swipe up), using the 0.3s ease-out
  transition.  A gesture that starts while the bar is up is forwarded to the
  page (see forwardTouch) so the same drag keeps scrolling while the bar
  slides; a plain tap on the page still hides the bar.  On hiding, the page
  container is brought to the front 320ms after the slide starts
  (`restoreContentFront`), otherwise it covered the bar's top 50px instantly
  and the slide-down looked faster than the slide-up.  The action bar is
  stacked above the mini bar (`#action-bar-area{z-index:1}`,
  `#mini-bar{z-index:0}`) so it slides down in front of the mini bar strip
  instead of tucking behind it.
- Contracted: the bar slides down (`translateY(100%)`), only the 30px mini bar
  (lock + host) remains, page in front and scrollable. Tapping the mini bar
  expands it.  The mini bar is always laid out while a page is rendered; it is
  only *visible* when the action bar has slid down (after a page finishes
  loading, or when the page is touched/scrolled), exactly as on BB10.
Menus, dialogs, screens and URL editing always expand the bar first.

URL editing: Android focus is moved to the chrome WebView from the bar's
touchstart handler, *before* the URL field receives DOM focus.  Requesting it
from the field's focus handler made the WebView blur the field again (a focus
ping-pong that stole every key event).  The blur handler also waits a tick and
only leaves editing if the field really lost focus.  The soft keyboard is
requested on focus (`Lumina.showKeyboard(true)`, targeting the chrome WebView)
and hidden on blur.  The editing bar mirrors BB10: expanded field with the
accent border and selected text, a clear (x) button, a pipe, and the cancel
button.

The tab menu is full height, over the action bar (stock
`extensions/tabbar/styles/style.css`: `#tab-bar{bottom:0;top:0}`); the strip
right of the panel stays transparent so the tab icon shows through and tapping
it (or the strip) closes the menu.

## 7.05 Scaling model

The chrome is authored in BB10 design units (720x720 reference).  Rules:

- Layout values come from the stock CSS (design units) or are ratios of the
  viewport (percentages), never measured pixels: the tab panel is 82.2% wide
  (`592/720`), the slide distance is its measured width at runtime, the page
  rectangle comes from `window.innerWidth/innerHeight`, the mini-bar height is
  read from the DOM, and heights use `height:100%` rather than a fixed bar size.
- `LuminaBridge.CONTENT_WIDTH/CONTENT_HEIGHT` are only initial defaults; the
  chrome pushes the real viewport geometry on every layout.
- The chrome viewport width is generated at runtime from the screen's
  physical width (`LuminaActivity.AssetClient.serveIndex` patches the
  `width=720` meta in `chrome/index.html`).  This is the BB10 model: design
  units == physical pixels, so the stock per-resolution stylesheets match and
  the bridge can position page WebViews 1:1 with the numbers the chrome
  reports.  The stock stylesheets cover 720x720 and 720x1280 (design-unit-8),
  768x1280 (design-unit-10), 1080x1920 and 1440x1440 (design-unit-12), with a
  720x720 variant in design-unit-9; a screen outside those classes falls back
  to the base CSS, exactly as the stock browser does.  The matching
  `design-unit-N.css` is linked at runtime (`width 720 -> 8`, `768 -> 10`,
  `1080/1440 -> 12`) because the stock index only links one per device.

## 7.06 Editing bar and new tab page

- Editing uses the stock elements, as browser.js does: `#stop` is shown in
  the field with `urlRightPadding`, and `#contracturl` (the cancel icon) is
  revealed.  The clear icon is the stock circle-x
  (`dark/design-units-N/core_textinput_icon_delete_d.png`, one asset per
  device class, the same files the search-cancel rule uses) - it matches the
  phone capture at x 553..584 vs 554..585.  The cancel icon is centred
  with `min-height:100%`; a 1px match against the phone capture
  (centre 673,681 vs 672,680).  The clear handler focuses the field
  *before* clearing it (the focus handler restores the URL otherwise), and
  the cancel button calls `exitEditing()` directly - `blur()` did not move
  DOM focus, so it never left the editing state.  The two icons now use our
  own state machine (`enterEditing`/`exitEditing`/`clearAddressField` with an
  `editGeneration` guard and a shared tap binder that handles touches on
  touchend, keeping focus on the field) instead of mirroring the stock DOM
  class juggling.  Submitting the address bar (Enter) had three bugs that
  together froze the bar in its editing layout with the previous URL while
  the new page loaded (verified in logcat):
  1. the exit was deferred to the blur handler's async guard, which bailed
     when the field regained focus - now Enter exits editing synchronously
     and keeps the submitted URL until the page reports its own;
  2. exiting bounced Android focus between the chrome and page WebViews,
     and each programmatic re-focus re-entered editing in a loop - now a
     `suppressFocus` flag ignores programmatic focus after an exit until a
     real touch, and `enterEditing` claims input focus for the chrome so
     hardware keys reach the field;
  3. the page's layout scroll-to-top right after becoming visible was read
     as a user scroll-up and re-expanded the bar - reveals are now ignored
     for 600ms after a load contracts the bar.  A page navigation also
     force-exits editing in `onPageStarted`.  The clear icon is only shown while the field has text
  (`updateClearButton` on input/enter/clear, together with the field's right
  padding), and touching or dragging the page area exits editing.  The URL field uses a
  30-design-unit font: the stock CSS sets none, and the phone's text is
  ~27px tall.
- New tab page: recently visited sites from the history table
  (`LuminaStore.recentJson`, one row per URL, most recent first), rendered as
  the stock 3-column grid with the default web image, title and domain.
  Favourites/pinned sites are a future option.

## 7.1 Layout/stacking rules learned

- The start page must stay at a low `z-index` (1) and screens at 10: the
  stock overflow menu and dialog are `z-index:100`, and giving the start page
  500 made it swallow menu taps.
- The overflow menu on a 720x720 screen fits 9 rows of 80 px.  With 10 items
  the last rows are off-screen (Settings was unreachable); the menu is now 8
  items.
- `.listItemContents` children need `min-width:0` and nowrap/ellipsis, and row
  actions are absolutely positioned on the right, otherwise a long URL pushes
  the action outside the row.
- `#contracturl` is `.hidden` by default; `display` CSS cannot override
  `.hidden`'s `!important`, so JS must toggle the class.

---

## 7.2 Overflow menu (IN PROGRESS - resume here)

Goal: match the BB10 overflow menu.  Reference captures (all saved):
`reference-design/bb10-overflow-menu-0-tabs.png`,
`bb10-overflow-menu-1-tab-from-top.png`,
`bb10-overflow-menu-1-tab-from-bottom.png`.

### What the stock source says (browser.js)

The items are defined once and collected into arrays (grep `R.items.SHOW_SETTINGS`):

    V = [SHOW_SETTINGS, SHOW_DOWNLOADS, SELECT_ITEMS, SAVE_PAGE, SITE_INFO,
         ADD_TO_HOME_SCREEN, ADD_BOOKMARK, READER, FIND_ON_PAGE, FORWARD,
         RELOAD, MORE]
    q = [SHOW_SETTINGS, SHOW_DOWNLOADS, SELECT_ITEMS, FORWARD, MORE]
    W = [SITE_INFO, FORWARD, RELOAD, MORE]      // "Restricted" chrome mode

Dynamic rules seen in the source:
- `SELECT_ITEMS` is removed from the menu right after creation (unless the
  private-browsing setting enables it in the tabbar variant).
- `MORE` is inserted (with a context-menu callback) only when there are extra
  items; otherwise removed.  MORE is rendered with `isMore` styling (smaller
  text, flipped image).
- `ADD_BOOKMARK` <-> `EDIT_BOOKMARK` swap depending on `isBookmarked(url)`;
  both removed in Private mode.
- `ADD_TO_HOME_SCREEN` removed in Private mode or for an invalid/non-http URL.
- `ADD_SEARCH` is inserted before `SITE_INFO` when search descriptors exist.
- `FORWARD`: enabled when `historyCanNavigateForward()`, else removed.
- `SAVE_PAGE` / `READER` / `FIND_ON_PAGE` / `RELOAD` / `SITE_INFO` are
  page-dependent and are removed when there is no usable page.

### Labels (locales/en-US.json is an ARRAY indexed by translate id)

116 Find on Page, 117 Invert Colors, 118 Pause, 119 Resume, 120 Read,
121 Read Selection, 122 Settings, 123 Downloads, 124 Save Page, 125 Add Search,
126 Site Info, 127 Add to Home Screen, 128 Add Bookmark, 129 Edit Bookmark,
130 Reader, 131 Forward, 132 Reload, 133 Select Items, 134 Select All,
135 Cancel Selection.  (97 = More, 107 = Close, 81/84/85/77 = shortcut letters n/l/s/r.)

### Current evidence for the 0-tabs capture

- The menu panel is the right 448px; rows are 80 design units tall and
  bottom-aligned above the action bar area.
- Icon/text bands found at y ~400, ~480, ~560 (and a band at ~660 which is
  the action bar area behind the panel).
- OCR (tesseract, installed at /opt/homebrew/bin/tesseract) reads only
  "Settings", "Downloads", "Forward" - the other rows are dim/disabled.
- Working conclusion (NOT yet fully confirmed): the 0-tabs menu is
  `[Settings, Downloads, Forward]`, i.e. V with every page-dependent item
  removed.  An icon-correlation attempt against stock assets was
  inconclusive (weak scores, rows may be off by one).

### Current code (to be replaced)

`chrome.js` still has the old Lumina menu (line ~378):

    MENU_ITEMS = [New Tab, <bookmark toggle>, Bookmarks, History, Downloads,
                  Find on Page, Settings, About Lumina]

It renders into `#OverflowMenu` as `.overflow-menu` rows (`toggleOverflowMenu`)
and closes on outside taps.  Keep that plumbing, replace the item list.

### DONE: 0-tabs menu (verified against the capture)

Entries are **Settings, Downloads, Select Items, Forward** - the stock `q`
array for the new-tab/tabbar state ([Settings, Downloads, Select Items,
Forward, More]) with More dropped when there is nothing extra and Select
Items only removed in private browsing.  Forward is the 4th row at the
bottom edge and is disabled (dimmed) when the history cannot navigate
forward, exactly like `browser.js` enableItem/disableItem.  In the phone
capture Forward sat behind the action bar (which is why the menu must be in
front of the bar); row 3 (Select Items) is the highlighted one in the
capture.  Earlier OCR read row 3 as both "Forward" and "Select Items" - the
4-row stock list settles it.

Two layout facts fixed against the capture:
- The stock `.overflow-menu` is a full-height overlay (`top:0;bottom:0`,
  `z-index:100`) drawn in front of the action bar, and it is bottom-packed
  (`-webkit-box-pack:end`).  `toggleOverflowMenu` sets the menu height to
  `window.innerHeight`, so the last entry sits at the bottom edge of the
  screen and the panel covers the action bar (dynamic, no fixed pixel
  geometry).
- BB10 sets `document.body.style.fontSize` from `iris/application`
  `systemFontSize` (clamped to 30..54px in `iris/startup`; every stock
  `font-size-*` class is relative to it).  Android has no such setting, so
  `applySystemFontSize` uses 3.75 design units (=30px at du-8, read from the
  loaded design-unit stylesheet).  Menu text now matches the capture within
  1-3px.

Wired: Settings opens the settings screen.  Downloads and Select Items are
placeholders (no downloads service / selection mode yet).

### Page-open menu (implemented from browser.js V + showOverflowMenu)

`pageOverflowItems()` builds the stock V list [Settings, Downloads, Save
Page, Site Info, Add to Home Screen, Add Bookmark, Reader, Find on Page,
Forward, Reload, More] and applies the source rules:

- Select Items is removed.
- Forward disabled unless `canGoForward`; Save Page disabled for
  about/local/file URLs.
- Add to Home Screen disabled unless the URL is http/ftp/rtsp/websearch and
  omitted in a private tab; Add/Edit Bookmark swap by `isBookmarked` and are
  both omitted in a private tab (Edit opens a rename dialog, backed by the
  upserting `addBookmark`).
- More is omitted (no context-menu callback is passed).
- ADD_SEARCH (search descriptors) and the platform-menu items (Share, Open in
  Private Browsing in the capture) are outside browser.js and not
  implemented yet; Site Info, Save Page, Add to Home Screen, Reader and
  Downloads are placeholders until their services exist.

### Earlier row measurements (superseded but kept for the method)

Icon bands in the icon column (x 30..120 of the 448px panel):
413..456, 499..525(+534..537), 556..635, 660..702.  With 80du rows
bottom-aligned that reads as rows starting near y 400, 480, 560 (and the
660..702 band is likely the action bar area).  Text bands: 422..443,
504..525, 556..635.  Correlation of row icons against stock assets was weak:
row400 -> ic_settings (0.02), row480 -> ic_downloads (0.15),
row560 -> ic_downloads (0.18) - row 560 is suspicious, may be off by one.
Inverting + boosting the crop and re-running tesseract gave the same three
labels (Settings, Downloads, Forward), so the enabled rows are those three.

### Next steps

1. Confirm the 0-tabs row count/entries (re-crop each row precisely, e.g.
   y 400/480/560, compare icons against `assets/ic_settings.png`,
   `ic_downloads.png`, `ic_next.png`, `ic_overflow_more*.png`; or read the
   two other captures the same way).
2. Do the same for the two 1-tab captures ("from top" = overflow opened at
   the top of the menu? "from bottom" = scrolled menu bottom) and list their
   entries.
3. Replace `MENU_ITEMS` in chrome.js with the BB10 set, keeping the 448px
   panel / `.menu-item` row styling and stock icons; wire the entries we can
   back (Settings, Downloads, Find on Page, Reader fallback, Reload,
   Forward, Add Bookmark/Edit, Site Info, Add Search, Add to Home Screen).
4. Keep the menu's 448px width and `show-menu` translate(-472px) behaviour.

Useful workflow: crop with `sips -c H W --cropOffset y x`, enlarge with
`sips -z`, and for low-contrast text write an inverted/boosted BMP with
Python and run `tesseract <png> stdout --psm 6`.

## 7.3 The Workorder (implemented so far)

1. K/H/W tab-menu shortcuts: a document keydown handler maps K -> bookmarks,
   H -> history, W -> new tab while the tab menu is open (ignores text
   fields and modifier keys).  Verified on the emulator: K opened Bookmarks.
2. Select Items: the 0-tab overflow row enters selection mode on the start
   page.  Tiles become checkable (stock gridItemChecked checkmark), a bar at
   the top offers Cancel / Select All / Delete, and Delete removes the
   selected URLs from history (new bridge `deleteHistoryUrl`).  Leaving the
   start page ends selection mode.  Row click verified; a pixel sample of the
   top strip after the tap matched the selection bar, but the emulator's
   stale screencaps make visual confirmation unreliable.  PARKED at the
   user's request - do not polish further unless asked.
3. Add to Home Screen: `Lumina.addToHomeScreen(url, title)` pins a launcher
   shortcut (ShortcutManager.requestPinShortcut on API 26+, the legacy
   INSTALL_SHORTCUT broadcast below that, permission in the manifest).  The
   shortcut intent is `ca.brewberry.lumina.OPEN_URL` with the URL extra;
   LuminaActivity consumes it at launch (`takePendingUrl` in chrome.js) or
   via onNewIntent (`window.luminaOpenUrl`).  Verified: launching
   `am start -a ca.brewberry.lumina.OPEN_URL --es url https://example.com/`
   loads the page in the first tab (`loadUrl id=1`).  The pin dialog itself
   is system UI and was not driven on the emulator (flaky tap routing).
4. Share and Open in <App>: page-menu rows using Android intents
   (`Lumina.share`, `Lumina.openInApp` / `resolveAppLabel`); the Open row is
   greyed out when nothing resolves and shows the resolving app's name.

## 7.35 Dialogs

`showLocalDialog` and `showScriptDialog` now build the stock dialog DOM
(browser.js showDialog): `.dialog-content-container` with a
`.dialog-titlebar font-size-l font-weight-medium`, `.dialog-content`, an
optional `.dialog-input-container`/`.dialog-input`, and a `.dialog-buttons`
strip of `button.dialog-button`.  With the stock CSS (light #FEFEFE panel,
24du margins/padding, 88du buttons, hairline separators) the popups look like
the BB10 browser's instead of the bare default buttons.

## 7.4 Loading gauge

`#lumina-progress` is a viewport-anchored blue gauge (stock #load-progress-bar
behaviour) instead of a child of the action bar, which hid it whenever the bar
slid away.  `positionProgress()` puts it at the measured top edge of whichever
bar is visible - the action bar (bottom=80 at du-8) while expanded, the mini
bar (bottom=30) once contracted, like the stock `mini-bar-visible`.  Its
height is the design-unit factor x 0.5 (the stock du-8 4px gauge); width
follows `setProgress` from page load progress.  Verified in logcat: widths
10->21->38->100% at bottom=80, then bottom=30 when the bar contracts.

## 8. BB10-side project status (parked)

- WPE WebKit 2.54.4 engine for BB10 lives in `engine/`, packaged in
  `engine/browser2026/` as a self-contained bar (`Browser2026.bar`).
- The BB10 port was stable enough to boot the stock chrome, render pages,
  forward touch/keyboard, and handle menus/dialogs/downloads, but several
  Classic units hit **kernel resets** in `vm_pageio`/`devb-sdmmc` while running
  it.  Single shared WebProcess is the default again; multi-process is opt-in
  and experimental.  Incident notes: `engine/docs/INCIDENT-2026-12-13.md`.
- Latest BB10 app builds were 1.0.0.98 on bb10root/wireless/webkit.  Do not
  deploy new WPE builds to the person's phones without explicit approval.
- The Android port does **not** use the WPE engine at all: it uses the Android
  system WebView.

---

## 9. Device state at compaction time

- `bb10root` (169.254.0.1), `bb10wireless` (192.168.0.99),
  `bb10webkit` (192.168.0.98): reachable over SSH when powered and on
  network.  Check before use; the phones may be locked.
- Android emulator (`emulator-5554`), user-managed AVD, 720x720, API 32,
  density 280 (1.75).  The latest Lumina debug APK is installed and runs.
  The IME was temporarily disabled/enabled during testing and is enabled now;
  `show_ime_with_hard_keyboard` is back to 0.  Do not start/stop the AVD.
- The last build includes: scroll-driven action bar, forwarded page gestures,
  rewritten editing state machine, circle-x clear icon, 30du URL font,
  runtime viewport width + design-unit stylesheet selection, recent-sites
  new tab page and the action-bar-above-mini-bar z-order.  The overflow menu
  is still the old 8-item Lumina menu (see 7.2).
- Host `/tmp` reference conversions may be gone after a reboot; the reference
  screenshots are saved in `reference-design/` at the repository root.

---

## 10. Bookmarks screen in the BB10 look

Done 2026-12-17, rewritten from the stock `browser.js` bookmark list and
`edit_bookmark` behaviour:

- Rows use the stock list markup: default bookmark image
  (`av_default_bookmark_list_dark.png`) with a lock badge (`ic_lock_badge.png`)
  for https URLs, tags as the description ("Tags: a, b") else the URL.
- A search field filters rows live on title, URL and tags (rows toggled with
  `display:none`, no rebuild).  Empty state keeps the stock wording: "No
  bookmarks. After you add bookmarks, they will be located here."
- Hold on a row (touch or mouse, 500 ms, 10 px jitter tolerated) opens the
  stock context menu (`#contextMenu`, `showFullContextMenu`): Open in New Tab,
  Copy Link, Edit Bookmark, Delete.  The click that follows the release is
  swallowed globally for 600 ms so it cannot activate the row that just
  appeared under the finger.
- Edit/Add Bookmark sheet: Title/URL/Tags with stock placeholders, Save in the
  header, validation ("Please enter a title", "Please enter a valid
  address", "This address is already bookmarked"), renaming removes the old
  row.  The form container needs the `dark` class - without it the stock
  inputs render as light controls.
- The overflow menu's Add/Edit Bookmark entries open the same sheet.
- `bookmarks` gained a `tags` column (DB_VERSION 2, ALTER in onUpgrade).
- Verified end-to-end on the emulator: list, hold menu, edit with validation,
  save (DB updated), search filter, delete, Add Bookmark from a page menu.

Capture note: on this emulator `screencap` and `WebView.draw()` both miss the
composited `#contextMenu` layer (the DOM reports it at 272,0 448x720, visible,
opacity 1, topmost in `elementFromPoint`).  Use the WebView DevTools socket
instead: `adb forward tcp:9222 localabstract:webview_devtools_remote_<pid>`
then `Page.captureScreenshot` over the websocket.  Helpers:
`android/lumina/tools/shot.sh` (screenshot), `tools/cdp-eval.js` (evaluate JS
in the chrome WebView), `tools/cdp-shot.js`.

---

## 11. Renamed to Brochure (2026-12-17)

The app is now **Brochure** everywhere:

- applicationId / namespace / Java package: `ca.brewberry.brochure`
  (`BrochureActivity`, `BrochureBridge`, `BrochureStore`)
- JS bridge: `window.Brochure` (+ `window.BrochureEvents`), shim file
  `brochure-shim.js`, back handler `window.brochureBack`
- asset origin `https://brochure.brewberry.ca`, shortcut action
  `ca.brewberry.brochure.OPEN_URL`, database `brochure.db`
- internal CSS ids/classes `brochure-*`, launcher label "Brochure"
- Old data was migrated from `ca.brewberry.lumina` (emulator: 3 bookmarks,
  phone: 15 history rows) via `run-as` file copy; the old package is still
  installed on both devices and can be removed with
  `adb -s <serial> uninstall ca.brewberry.lumina` once the new app is confirmed.

Earlier sections of this document still use the old Lumina name - they
describe the same app.

---

## 12. Jelly parity (LineageOS browser features)

Ported into Brochure's own architecture (Java bridge + BB10 chrome UI), using
`reference/jelly` (lineage-19.1) as the functional spec:

- **Search suggestions** in the address bar: native fetch in
  `BrochureBridge.fetchSuggestions` (Google/DuckDuckGo/Bing endpoints, chosen
  by the `suggestion_provider` setting, falling back to `search_engine`),
  delivered as a `suggestions` event, rendered above the action bar, debounced,
  200ms, stale answers ignored, tap = search.  Separate Suggestion Provider row.
- **Find in page**: stock BB10 find bar wired to `findInPage`/`findNext`/
  `clearFind` + `setFindListener` counter (`1/1`, 0-based ordinal + 1).
- **SSL errors**: `onReceivedSslError` stores the handler, dispatches
  `sslError` with a reason; the chrome shows the Security Warning dialog with
  Continue/Cancel; `sslResponse` proceeds or cancels.  Verified against
  self-signed.badssl.com.  The mini-bar certificate state shows failed.
- **HTTP auth**: `onReceivedHttpAuthRequest` -> Sign In dialog (username,
  password) -> `httpAuthResponse`.
- **Downloads**: the listener raises `downloadRequest`; the chrome asks, then
  `downloadFile` enqueues into DownloadManager; the Downloads screen lists
  them (`getDownloads`), opens (`openDownload`) and deletes (`removeDownload`).
- **File uploads**: `onShowFileChooser` -> system picker via
  `BrochureActivity.startFileChooser` + `onActivityResult`.
- **Geolocation**: runtime permission flow (`onGeolocationPermissionsShowPrompt`
  -> `requestPermissions` -> `onPermissionsResult`), plus a Location setting
  that denies without asking.
- **Fullscreen video**: `onShowCustomView`/`onHideCustomView` in
  `BrochureActivity` (custom view over everything, Back exits).
- **Desktop mode**: UA/platform swap (`applyUserAgent`), wide viewport and
  overview mode, setting row; verified desktop UA on a page.
- **Do Not Track**: DNT header on main-frame loads; setting row.
- **Print / Save as PDF**: Save Page opens Android's print sheet
  (`printPage` -> PrintManager).
- **Advanced share**: Share with the Share Screenshots setting captures the
  page area with PixelCopy and shares a PNG through MediaStore (API 29+;
  text otherwise).
- **Look Lock** (FLAG_SECURE), **Accept Cookies**, **Enable JavaScript**,
  **Clear Cookies**, **Share Screenshots** settings; cookie acceptance follows
  the selected tab (off while a private tab is active); cookies flushed onStop;
  private tabs disable DOM storage and database.
- Not applicable: Jelly's reach mode (the BB10 bar is bottom-anchored already).
- Deliberately different: Jelly strips "wv" from the UA; Brochure keeps the
  honest engine string and appends its own token.
