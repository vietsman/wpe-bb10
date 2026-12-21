# Brochure (Android)

BlackBerry 10 style browser chrome for Android, targeting LineageOS 19.1
(Android 12L, API 32) and using the system WebView (Chromium) as the page
engine, same as LineageOS's own default browser.

Package: `ca.brewberry.brochure` (brewberry.ca)

## Architecture

The stock BB10 chrome CSS/DOM is reused; BlackBerry's `browser.js` is replaced
with our own `brochure.js`.  There is no BB10 API contract in the app.

```
BrochureActivity
├── chrome WebView   (stock index.html + chrome.css + design-unit-8.css,
│                     our brochure.js, served from assets at
│                     https://brochure.brewberry.ca)
└── page WebViews    (one per tab, android.webkit.WebView, positioned in the
                      content rectangle below the action bar)
```

`brochure.js` talks to Android through `window.Brochure`
(`BrochureBridge.java`), a small Android-shaped API:

| Method | Purpose |
|---|---|
| `createTab()` / `closeTab(id)` / `selectTab(id)` | tab lifecycle |
| `loadUrl(id, url)` / `goBack` / `goForward` / `reload` / `stop` | navigation |
| `setGeometry(id, x, y, w, h)` / `getViewport(id)` | page placement |
| `setPageVisible(id, visible)` | hide the empty tab's page behind the start page |
| `setOverlayVisible(visible)` | raise the chrome for menus/dialogs |
| `setUrlFieldFocused(focused)` | hand focus between chrome and page |
| `showKeyboard(show)` | soft keyboard |
| `dialogResponse(handle, accepted, text)` | JS alert/confirm/prompt |
| `contextMenuResponse(action)` | context menu actions |
| `log(message)` | logcat (`BrochureBridge`) |

Page events are pushed back through `window.BrochureEvents.dispatch(name, json)`:
`pageStarted`, `pageCommitted`, `pageFinished`, `pageFailed`, `urlChanged`,
`titleChanged`, `progress`, `tabClosed`, `contextMenu`, `dialog`, `download`,
`openWindow`.

## Build and run

```sh
cd android/brochure
gradle :app:assembleDebug            # Gradle 9.x + AGP 9.x
adb install -r app/build/outputs/apk/debug/app-debug.apk
adb shell am start -n ca.brewberry.brochure/.BrochureActivity
```

`local.properties` points at the Android SDK and is machine-specific.

## Status

Implemented and exercised on the `BlackBerry_Classic` AVD (720x720, density
280, API 32):

- chrome boots with the stock BB10 action bar, URL field, back and overflow
  controls
- URL navigation through the stock URL field
- tabs (create/switch/close) with a BB10-styled tab switcher overlay
- overflow menu with stock menu item markup
- context menu request/response (link, image, editable, selection)
- JS alert/confirm/prompt dialogs in the stock dialog DOM
- find-in-page hooks
- start page for empty tabs using the BB10 browser icon and stock row icons
- BB10-style host-only URL display when the field is not being edited
- per-item stock icons in the overflow menu
- long-press context menu, downloads through Android DownloadManager

- start page as BB10's 3-column tile grid (234 px tiles on the Classic panel)
  fed by a real SQLite store (`BrochureStore`: bookmarks, history, settings)
- in-chrome screens for bookmarks, history and settings, all backed by that
  store, with delete / clear / search-engine / homepage / remember-history
  actions
- tab switcher rebuilt from the stock tabbar design (fixed option rows plus
  the open-tab list with thumbnails and close buttons)
- URL editing state: the field expands, back/tabs/overflow contract and the
  cancel button appears
- page-load progress bar above the action bar
- per-item stock icons in the overflow menu

Not finished:

- full private browsing (the row exists and private tabs skip history, but
  the shared WebView cookie jar is only cleared when the last tab closes)
- popup/new-window UI beyond the engine event
- favicon in the URL bar
- a downloads screen (downloads themselves work via DownloadManager)

## Notes

- The chrome is authored for 720 design units; the viewport meta is
  `width=720` so on the 720x720 Classic panel one CSS pixel is one device
  pixel.
- The stock chrome assets are BlackBerry's; this port is for personal use and
  is not redistributable.
