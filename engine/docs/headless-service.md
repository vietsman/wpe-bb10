# BB10 headless WebView service

`bb10-engine` owns WPE WebKit 2.54.4 and exposes one process-level WebView
service to the shell. It has two channels:

- **Synchronous control/state**: HTTP on `127.0.0.1:8765` (`POST /call`,
  `GET /state`, `GET /health`).
- **Asynchronous events**: WebSocket on `ws://127.0.0.1:8765/events`.

The service is headless: it creates the BB10 virtual screen and its 60 Hz
vblank source, but no Screen context and no on-screen window. The Screen
window backend remains in the WPE display implementation for later embedding.

## Build and deploy

```sh
# Cross-build the engine library (WPE 2.54.4)
engine/scripts/build-wpe.sh

# Cross-build the service
engine/scripts/build-engine-service.sh

# Deploy the runtime, child processes, fonts and ICU data
engine/scripts/push-wpe.sh bb10root
```

Run it on the phone:

```sh
D=/accounts/1000/shared/misc/bb10-wpe
LD_LIBRARY_PATH=$D/lib:/base/usr/lib:/lib \
WEBKIT_EXEC_PATH=$D/libexec/wpe-webkit-2.0 \
WEBKIT_INJECTED_BUNDLE_PATH=$D/lib/wpe-webkit-2.0/injected-bundle \
WEBKIT_SKIA_ENABLE_CPU_RENDERING=1 \
ICU_DATA=$D/share/icu \
FONTCONFIG_FILE=$D/etc/fonts/fonts.conf \
HOME=$D TMPDIR=$D/tmp \
BB10_ENGINE_PORT=8765 \
BB10_ENGINE_TOKEN=change-me \
$D/bb10-engine
```

For host-side access, forward the port:

```sh
ssh -f -N -L 18765:127.0.0.1:8765 bb10root
curl -s http://127.0.0.1:18765/health
```

Environment:

| Variable | Meaning |
|---|---|
| `BB10_ENGINE_PORT` | Listen port; `0` picks one. Default `0`. |
| `BB10_ENGINE_TOKEN` | Shared token; if set, required by `/call`, `/state` and `/events`. |
| `BB10_ENGINE_INFO` | Optional path for `{"port","token","pid"}` written at startup. |
| `BB10_NO_WINDOW` | Set by the service to `1`; prevents a Screen window. |
| `WEBKIT_SKIA_ENABLE_CPU_RENDERING` | Must be `1`; BB10 has no usable EGL display. |
| `WEBKIT_EXEC_PATH` | Directory containing `WPEWebProcess`/`WPENetworkProcess`. |
| `ICU_DATA` | Directory containing `icudt76l.dat`. |
| `GIO_EXTRA_MODULES` | Directory containing `libgioopenssl.so`; without it GIO has no TLS backend. |
| `SSL_CERT_FILE` | CA bundle for GIO/OpenSSL; without it every HTTPS page fails. |
| `FONTCONFIG_FILE` | Device font configuration. |

## View model

A view is an integer id. Ids start at 1 and are never reused. Each view has its
own `WebKitWebView`, its own page, and its own viewport size. All views share
one WebProcess (WebKit single-web-process mode), which keeps the BB10 address
space under control and avoids the second-launch failure of the QNX launcher.

The API is method-oriented. `POST /call` accepts form fields or query
parameters; `GET /call` also works for simple calls. `method=webview.foo` and
`method=foo` are equivalent. A view id is passed as `id` (or `arg0`); method
arguments are `arg1`, `arg2`, ... .

Responses are `text/plain` unless the method returns JSON. Errors start with
`ERR`.

## Core methods

| Method | Arguments | Result |
|---|---|---|
| `create` | none (optional `width`, `height`) | new view id |
| `destroy` / `delete` | `id` | `OK`; emits `Destroyed` |
| `load` / `loadUrl` / `loadURL` | `id`, url | `OK` |
| `loadHtml` / `loadStringWithBase` | `id`, html, base (optional) | `OK` |
| `loadString` | `id`, html | `OK` |
| `reload`, `stop` | `id` | `OK` |
| `goBack`, `goForward` | `id` | `OK` |
| `canGoBack`, `canGoForward` | `id` | `true` / `false` |
| `historyCanNavigateBack`, `historyCanNavigateForward` | `id` | `true` / `false` |
| `getUrl`, `getLocation`, `location` | `id` | URI |
| `getTitle` | `id` | title |
| `getState` | `id` | JSON view state |
| `state` | none | `{"views":[...]}` |
| `getViewport`, `viewport`, `contentRectangle` | `id` | `{"x","y","width","height"}` |
| `setGeometry` | `id`, x, y, width, height | `OK`; emits viewport property |
| `setVisible` | `id`, bool | `OK` |
| `setFocus`, `assignFocus`, `setActive` | `id`, bool | `OK` |
| `getHistoryList` | `id` | JSON array of `{url,title}` |
| `historyPosition`, `getHistoryPosition` | `id` | integer |
| `setHistoryPosition` | `id`, index | `OK` |
| `findString` | `id`, text | `0` (search starts asynchronously) |
| `executeJavaScript` | `id`, script | `OK`; emits `JavaScriptResult` |
| `snapshot`, `getSnapshot` | `id` | path to a PNG |
| `setBackgroundColor` | `id`, decimal RGB | `OK` |
| `setZoom` | `id`, factor | `OK` |
| `scale` | `id` | `1.0` |
| `setUserAgent`, `userAgent` | `id`, string / `id` | `OK` / user agent |
| `setEnableJavaScript` | `id`, bool | `OK` |

`getState` returns:

```json
{"id":1,"url":"https://example.com/","title":"Example","loading":false,
 "progress":1.0,"canGoBack":false,"canGoForward":false,
 "x":0,"y":0,"width":720,"height":720,"visible":true,"focused":false}
```

`progress` is `0.0`–`1.0` in the state API; the event stream uses `0`–`100`
because the stock shell's `PropertyLoadProgressEvent` handler parses an integer
percentage.

## Event filtering

The shell enables events per view:

- `setAllPropertyChangedEventsEnabled(id, bool)`
- `setPropertyChangedEventsEnabled(id, '["Title","LoadProgress",...]')`
- `setPropertyChangedEventEnabled(id, name, bool)`
- `setWebEventsEnabled(id, '["DocumentLoadFinished",...]')`
- `setWebEventEnabled(id, name, bool)`

The defaults are all-enabled, so a client that does not filter receives every
event. `status` and `snapshot` are not events.

## Events

Every event is a text WebSocket frame:

```json
{"event":"PropertyTitleEvent","id":1,"value":"Example"}
```

| Event | Value |
|---|---|
| `ready` | `null` (sent once when the socket opens) |
| `Created` | `{"id","width","height"}` |
| `Destroyed` | `null` |
| `Focus` | `{"isFocused":bool,"webviewId":id}` |
| `DocumentLoadStarted` | URL string |
| `DocumentLoadCommitted` | URL string |
| `DocumentLoadFinished` | URL string |
| `DocumentLoadFailed` | `{"uri","message"}` |
| `LocationChange` | `{"url","navigationType":"Other"}` |
| `PropertyLocationEvent` | URL string |
| `PropertyTitleEvent` | title string |
| `PropertyLoadProgressEvent` | percentage, `0`–`100` |
| `PropertyCanGoBackEvent` | `true` / `false` |
| `PropertyCanGoForwardEvent` | `true` / `false` |
| `PropertyViewportEvent` | `{"x","y","width","height"}` |
| `PropertyVisibleEvent` | `true` / `false` |
| `JavaScriptResult` | `{"success":true,"result":...}` or `{"success":false,"error":"..."}` |

The engine also accepts the Screen/`webview.*` methods that the stock shell
calls but that have no headless meaning; they return benign values. Z-order,
sensitivity, popup windows, downloads, dialogs, input methods and VKB are not
implemented in the headless service; the Screen embedding backend is where
those belong.

## Example

```sh
TOKEN=change-me
BASE=http://127.0.0.1:18765

id=$(curl -s -X POST -d "method=create&token=$TOKEN" $BASE/call)
curl -s -X POST --data-urlencode method=loadHtml --data-urlencode id=$id \
  --data-urlencode 'arg1=<title>Hello</title><h1>Hello</h1>' \
  --data-urlencode token=$TOKEN $BASE/call
sleep 2
curl -s "$BASE/call?method=getState&id=$id&token=$TOKEN"
curl -s "$BASE/call?method=snapshot&id=$id&token=$TOKEN"
```

Minimal WebSocket client: connect to `/events?token=...`, then read text
frames until the load finishes.

## Reliability notes

- The UI↔WebProcess socketpair is `SOCK_DGRAM` on QNX (QNX's `socketpair`
  rejects `SOCK_SEQPACKET`). Datagram IPC is lossy when the default queue
  overflows, which made the second view's `DidFinishLoad` disappear. Patch 0034
  sets 1 MiB `SO_RCVBUF`/`SO_SNDBUF` on both sides; this is required for
  multi-view loads.
- All views run in one WebProcess (patch 0045). This also keeps the 2 GB BB10
  address space usable.
- HTTPS requires **both** `GIO_EXTRA_MODULES=$DEST/lib/gio/modules` (so GIO
  loads `libgioopenssl.so`) and `SSL_CERT_FILE=$DEST/etc/ssl/certs/ca-certificates.crt`.
  Without them GIO returns "TLS support is not available" for every HTTPS URL;
  HTTP still works. `push-wpe.sh` now deploys the CA bundle.
- A failed library load poisons that path until reboot. `push-wpe.sh` stops the
  runtime, replaces symlinks with regular files, runs `pathtrust`, and only
  then leaves the runtime ready to start.
- Do **not** reboot the Classic with `shutdown -r now`: on this device it can
  hang at boot. Ask for a manual power cycle. Avoid reboot unless absolutely
  necessary; deploy with the runtime stopped instead.
