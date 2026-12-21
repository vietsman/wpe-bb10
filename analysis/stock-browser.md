# Stock BB10 Browser — REA findings

Static study of the shipped BlackBerry 10 10.3.3 browser used to finish
Browser 2026.  The target is the stock app's native side, not the JavaScript
chrome (that contract is in `analysis/README.md`).

## Targets

| File | SHA-256 |
|---|---|
| `weblauncher` (`/base/usr/bin/weblauncher`) | `bcb756cacf701e4c29c4dab4614c0b3a89a03aa240bcdbb2420ed47b05ccfc49` |
| `libwebkit.so.0.1` | `fb35560a1df4453f89b04cf4a5b5351d5e5c8eb078b3518c0608fecc2fa24923` |
| `libwebkitplatform.so.0.1` | `4cd4466a7284ecf09f0711f59469b8a0ef8f4f87483d875ab8afa4d88ac60756` |

Tool: Hopper provider through REA 7.1.0.  Evidence IDs are from the session
that produced them.

## 1. `weblauncher` dispatch — argv[0] is the mode switch

`weblauncher` at `0x2d224` (Evidence `ev_27b76caba6fc111f162f5b93d485ba9b36d68ba79c872818d9cdc3d3cc618d1d`):

```c
if (strcmp("weblauncher", **__progname) == 0) {
    /* run the app: chrome, WebView manager, graphics, fonts */
    ...
} else if (argc > 4) {
    /* delegate/child launch */
    ...
} else {
    log("v1 zygote no longer supported");
}
```

An ELF entry wrapper that execs `/base/usr/bin/weblauncher` with the app path
as `argv[0]` hits the `else` branch and shuts down.  Browser 2026 sets
`argv[0] = "weblauncher"`; this is the root cause of the earlier
`v1 zygote no longer supported` failure.

## 2. `webview.*` is a thin dispatcher in `weblauncher`

`sub_bd2dc` (Evidence `ev_9db9c74440039f4437c3f6c8b254bf6db75a0435a05e7471caae944a812cddb2`,
51k pseudocode units) registers every `webview.<method>` string with a handler.
Examples:

| JS method | Handler |
|---|---|
| `webview.applicationWindowGroup` | `0xd9f41` |
| `webview.createTouchInputSession` | `0xd8c05` |
| `webview.destroyTouchInputSession` | `0xd82c5` |
| `webview.jsScreenWindowHandle` | `0xd3159` |
| `webview.setKeyboardVisible` | `0xc8fc9` |
| `webview.setVisible` | `0xc6f55` |
| `webview.zOrder` | `0xcf681` |
| `webview.viewport` | `0xd06c5` |

Each handler parses the webview id and arguments, looks the `QNXWebView` up in
a guarded table, and calls the corresponding C++ method.  There is no hidden
protocol: Browser 2026's bridge can reproduce the same calls over HTTP.

`webview.jsScreenWindowHandle` (Evidence
`ev_ee8dbf716e0b14be4f99f6ab80ff864dd86abe4ea833dd0c66c5bb3dd0da1279`) returns
`String::fromSignedInteger` of a **process-local** Screen window handle obtained
from the `QNXWebView`.  It cannot be passed to another process; Browser 2026
keeps returning `0` and positions its own Screen window instead.

## 3. Touch input session — create it on the owning context

`QNXWebView::requestSession` → `QNXWebPage::requestSession` →
`BlackBerryPlatformScreenPrivate::createTouchInputSession`, which is `sub_dafc0`
in `libwebkitplatform` (Evidence
`ev_00bfe7c269163bbe5d3daba636d4a05cc8b4679ae0300f651a26d09deee27c57`).

Decompiled body (trimmed):

```c
if (DeviceInfo::instance()->isCapacitiveKeyboard()) {
    if (m_touchSession)
        screen_destroy_session(m_touchSession);

    if (screen_create_session_type(&m_touchSession, m_context,
            SCREEN_EVENT_MTOUCH_TOUCH) == 0) {
        int zorder = -1;
        screen_set_session_property_iv(m_touchSession, SCREEN_PROPERTY_ZORDER, &zorder);
        screen_flush_context(m_context, 0);
    }
}
```

Assembly confirms the constants: `r2 = 0x64` (`100` =
`SCREEN_EVENT_MTOUCH_TOUCH`), `r1 = 0x36` (`54` =
`SCREEN_PROPERTY_ZORDER`), `r3 = -1`.

The important fact is **which context**: `sub_dafc0` receives the platform
screen object that owns the window.  Browser 2026 originally created the
session on the service display while each page used a per-view
`WPEDisplayBB10`.  That session received nothing.  The engine now creates one
session per view context and pumps `screen_get_event` there.

`screen_get_event`, not `bps_get_event`: `libwebkitplatform` imports
`screen_get_event` and does not import `bps_get_event` or
`screen_request_events`.  The app-side interposer therefore hooks
`screen_get_event`.

## 4. Screen event fields

The stock input path uses `SCREEN_PROPERTY_POSITION`,
`SCREEN_PROPERTY_TOUCH_ID` and `SCREEN_PROPERTY_SEQUENCE_ID`.  Browser 2026 uses
`TOUCH_ID` as the WPE finger id; `SEQUENCE_ID` changes per event and cannot be
used for DOWN/MOVE/UP continuity.

## 5. What this changed in Browser 2026

- `engine/browser2026/native/browser.c`: `argv[0] = "weblauncher"`, dynamic
  `LD_PRELOAD` path.
- `engine/platform/bb10/bb10-input-forward.c`: interpose `screen_get_event`,
  forward `T kind touchId x y` and `K down keycode keyval mods`.
- `engine/service/engine-service.cpp`: per-view touch session and
  `screen_get_event` pump, page-relative coordinates, keyboard dispatch,
  `reset` for stale views.
- `engine/browser2026/native/chrome/bridge.js`: `reset` on connect, keyboard
  event stringify, native touch path by default.

## Limits of this study

- Hopper's public API could not enumerate every caller/callee in the 16 MB
  `libwebkit`; the `weblauncher` dispatcher and the platform session code are
  complete within the observed function bodies.
- The decompilation is provider pseudocode, not original source.  Field offsets
  and constants above were corroborated against the assembly.
- The stock `chrome/browser.js` contract comes from the separate static
  extraction in `analysis/README.md`.
