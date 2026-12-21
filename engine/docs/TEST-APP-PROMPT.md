# Prompt: Browser10 test app (platform integration + memory)

Copy this into the conversation that builds the BB10 app.

---

Build a minimal native BB10 test app for the Browser10 engine that exercises
four things: touch input, the virtual keyboard, window animations, and memory.
It must be a real installed app (so the BB10 navigator gives it input focus),
not an SSH-launched process. Launching apps from a shell does not work on these
devices; the app has to be tapped on the phone.

## What the app must do for WPE

The app is the platform owner. WPE only renders; the app provides everything
the engine cannot get from a separate process:

1. **Own the Screen context and window group.** Create the
   `SCREEN_APPLICATION_WINDOW` and `screen_create_window_group()`. Page views
   join this group; the WebProcess-owned page window lives in it.
2. **Own the touch session.** `screen_create_session_type(&session, context,
   SCREEN_EVENT_MTOUCH_TOUCH)`, set its z-order, `screen_flush_context()`, then
   `screen_request_events(context)` and drain events with BPS. Input focus
   belongs to this foregrounded app window; a background process cannot get it.
3. **Keep the app window sensitive and the page window insensitive.** The
   direct-render page window is `SCREEN_SENSITIVITY_NEVER` so touches arrive at
   the app window; the app forwards them to WPE.
4. **Forward touches to the engine** on `127.0.0.1:8766` (UDP), one packet per
   event, stable per-finger id:
   - touch: `T <kind> <touchId> <x> <y>` with kind 0=down, 1=move, 2=up
   - pointer: `P <buttons> <x> <y> <modifiers>`
   - key: `K <isDown> <scan> <sym> <modifiers>`
   `engine/platform/bb10/bb10-input-forward.c` implements this (and is the
   intended library for the app).
5. **Drive the virtual keyboard.** Listen on `127.0.0.1:8767` for `V 1`
   (show) / `V 0` (hide) sent by the engine when an editable element gains or
   loses focus, and call `virtualkeyboard_show()`/`virtualkeyboard_hide()`.
   Forward the keyboard's key events to the engine with the `K` packet or the
   `keyEvent` API method.
6. **Forward geometry.** Call `setGeometry(id, x, y, w, h)` on the engine when
   the content area changes; the engine writes
   `$TMPDIR/bb10-direct-geometry-<group>.txt`, which the WebProcess applies to
   the page window. `viewInfo` reports the applied values.
7. **Start and supervise the engine** (`bb10-engine`) with the runtime
   environment, or connect to one already running. Handle app
   background/foreground by pausing loads and hiding page windows.

## Engine API

`bb10-engine` listens on `127.0.0.1:8765` (token `gate0token` by default):

- `POST /call` (form) or `GET /call?method=...&token=...&id=N&arg1=...`
- methods: `create` (`group`, `type`), `loadURL`, `setGeometry x y w h`,
  `setVisible`, `setSensitivity`, `setZOrder`, `goBack`/`goForward`/`reload`,
  `executeJavaScript`, `snapshot`, `touch kind sequence x y`,
  `createTouchInputSession`/`destroyTouchInputSession`,
  `setPageCacheEnabled`, `setKeyboardVisible`, `keyEvent`, `destroy`
- `GET /state?token=...`, `GET /health`, `WS /events?token=...`
- view ids start at 1

## Environment

- Runtime `/accounts/1000/shared/misc/bb10-wpe`; every executable and library
  must be `/proc/boot/pathtrust`-ed before first load.
- GPU mode: `GRAPHICS_ROOT=/base/usr/lib/graphics/msm8960`, `ADRENO=A225`,
  no `WEBKIT_SKIA_ENABLE_CPU_RENDERING`.
- Engine env: `LD_LIBRARY_PATH`, `GIO_EXTRA_MODULES`, `SSL_CERT_FILE`,
  `WEBKIT_EXEC_PATH`, `WEBKIT_INJECTED_BUNDLE_PATH`, `ICU_DATA`,
  `FONTCONFIG_FILE`, `HOME`, `TMPDIR`, `BB10_ENGINE_PORT`, `BB10_ENGINE_TOKEN`.
- Devices: `bb10old` (192.168.0.82), `bb10webkit` (WiFi/USB), `bb10wireless`.
- Build machine: `alex@192.168.0.20`, container `bb10-wpe-dev`
  (`scripts/remote.sh` wakes it before connecting).
- Do not touch `/base`; never run `shutdown -r now`.

## App requirements

1. **Chrome**: a minimal bar with a URL field and a content area.
2. **Engine integration**: create a page view in our group, load URLs, apply
   geometry, subscribe to events.
3. **VKB test page**: an HTML page with a text input; tapping must show the
   keyboard and typed text must appear in the field.
4. **Animation test**: a button that changes the page geometry (e.g. URL bar
   height) and reports the applied geometry from `viewInfo`.
5. **Memory test**: a screen showing `pidin -p <pid> pmem` for the engine,
   WebProcess and NetworkProcess, refreshed once per second, plus a button that
   opens three tabs.

## Test-mode requirements

Build it for testing, not as a demo:

- **No fixed lifetime.** Do not exit after a timeout (the current owner app
  exits after 600 s, which ends the touch session mid-test). Run until the
  user closes the app.
- **Per-run logging.** Truncate the log at startup or use a pid-named file
  (`owner-<pid>.log`), and prefix every line with a timestamp and pid. The
  current append-mode log mixes lines from different runs.
- **A test panel** with one row per item, each writing a machine-readable
  result line (JSON):
  - touch: `{"test":"touch","before":0,"after":420,"ok":true}` - show
    `window.scrollY` before and after an upward swipe;
  - vkb: `{"test":"vkb","shown":true,"text":"abc","ok":true}`;
  - animation: record `viewInfo` geometry before/after
    `{"test":"animation","from":[0,0,720,690],"to":[0,0,720,600]}`;
  - memory: `{"test":"memory","engine":26,"web":107,"network":20}`.
- **Correct touch handling.** Use `SCREEN_PROPERTY_TOUCH_ID` as the stable
  finger id (not the event sequence), ignore MOVE events with no preceding
  DOWN, and do not scroll on a tap (DOWN+UP without movement).
- **Stay foregrounded.** Keep the app window sensitive; the direct-render page
  window stays insensitive. Do not exit when the page window closes.
- **Repeatable from a shell.** Root-injected touches
  (`bb10-swipe x1 y1 x2 y2 [pid]`) should drive the same code path, so the
  test can run without a human when the app is already open.

## Acceptance checklist

- Swiping the content scrolls the page (engine logs `forwarded touch`, page
  scroll position changes).
- Tapping the input shows the keyboard; typing changes the field value.
- Geometry changes reach the page window (`viewInfo` x/y/width/height).
- The memory screen shows all three processes; three tabs do not kill the
  engine.

## Notes

- Direct rendering is the default for grouped views (`BB10_NO_DIRECT=1` opts
  out).
- Back/forward cache capacity is 2 pages (stock BB10 used 3); the engine
  exposes only an on/off switch.
- The engine synthesizes scroll from touch and also calls `scrollBy`; WPE's
  public API does not expose a gesture coordinator.
- Keep the package unsigned-install friendly (root install through the
  installer PPS job), like the existing `Browser10 Owner` package.

## Must know about the WPE engine

- **WPE is WebKit for embedded devices.** This port targets QNX 6.6 on BB10
  with a custom WPEPlatform backend (`WPEDisplayBB10`, `WPEToplevelBB10`,
  `WPEViewBB10`) that presents through BlackBerry Screen windows.
- **It is multi-process.** `bb10-engine` is the UI process (owns
  `WebKitWebView` objects, Screen windows and the control API);
  `WPEWebProcess` runs JavaScript, layout, painting and the compositor;
  `WPENetworkProcess` handles networking. One shared WebProcess is used for all
  views (patch 0045).
- **The public API is C (GLib objects):** `WebKitWebView`, `WebKitSettings`,
  `WebKitWebContext`, `WebKitUserContentManager`, `WebKitUserScript`,
  `WebKitUserStyleSheet`, `WebKitNavigationPolicyDecision`, `WebKitDownload`,
  `WebKitFindController`, `WebKitWebsiteDataManager`, `WebKitCookieManager`,
  `WebKitInputMethodContext`.
- **There is no `qnx` object and no `webview.*` in WPE.** Chrome code must use
  standard web APIs plus a message bridge
  (`webkit_user_content_manager_register_script_message_handler` /
  `window.webkit.messageHandlers.<name>.postMessage`) or the engine's
  HTTP/WebSocket API.
- **Rendering on BB10:** page content appears in Screen child windows of the
  app's window group. Direct rendering is the default for grouped views: the
  WebProcess owns the presented page window and swaps GPU frames into it.
  `BB10_NO_DIRECT=1` opts out. The Skia GPU context runs on the Adreno 225 when
  `GRAPHICS_ROOT`/`ADRENO` are set.
- **Input:** the app process owns the Screen touch session; the engine receives
  forwarded touches on UDP `127.0.0.1:8766` (`T <kind> <id> <x> <y>`) and
  keyboard events as `K <down> <scan> <sym> <mods>`.
- **Virtual keyboard:** the engine signals show/hide on `127.0.0.1:8767`
  (`V 1`/`V 0`); the app calls `virtualkeyboard_show()`/`hide()`.
- **JavaScript engine:** modern JavaScriptCore. The JIT is on by default on
  QNX ARM and the DFG optimizing JIT is enabled for 32-bit ARM in this port.
- **Feature set:** video/audio, WebGL, WebRTC, MSE/EME, PDF and the GPU process
  are disabled; sandboxing is off. Memory is the main constraint on a 2 GB
  Classic (the shared `libWPEWebKit` mapping dominates).
- **Geometry:** `setGeometry(id, x, y, w, h)` drives the page window; the
  engine reports the applied rect through `viewInfo`/`PropertyViewportEvent`.
