# Stock WebKit/WebView vs WPE engine

Comparison limited to the two engines and the WebView API the chrome uses.

Sources: `analysis/contract-methods.txt`, `analysis/contract-events.txt`,
`engine/service/engine-service.cpp`, WPE 2.54.4 headers.

## 1. The two engines

| | Stock (2013) | WPE (ours) |
|---|---|---|
| Engine | WebKit 537.35 | WPE WebKit 2.54.4 |
| JSC | ES5, baseline JIT | ES2021+, JIT + baseline + DFG (32-bit build) |
| CSS | CSS3, old flexbox | modern flexbox/grid, variables, transforms |
| Networking | HTTP/1.1, old TLS | HTTP/2, TLS 1.2/1.3 (OpenSSL 3.5.7) |
| Media / WebGL / WebRTC / PDF / geolocation / notifications | present | disabled in this build |
| WebView API (`webview.*`) | **149 methods**, provided by the QNX WebView host |
| Native event bus | full set, provided by the QNX WebView host |

WPE is a pure web engine. It has no `webview.*` API and no BB10 event bus;
those belong to the QNX WebView layer that sits above the stock engine.

## 2. WebView API coverage

Distinct `webview.*` methods called by the chrome: **149**.

| Status in `engine-service.cpp` | Count |
|---|---|
| Explicitly implemented | 99 |
| Covered by `set*` / `enable*` / `notify*` fallbacks | 23 |
| **Handled** | **122 / 149** |
| **Missing** | **27** |

Missing, by category:

| Category | Methods |
|---|---|
| TTS | `ttsPause`, `ttsResume`, `ttsStop`, `ttsReadSelectedTextOrPage` |
| Notifications | `notificationClicked`, `notificationClosed`, `notificationError`, `notificationShown`, `notificationPermissionCheckResponse`, `updateNotificationPermission` |
| Scrolling animation | `animateScroll`, `startAnimatedScroll` |
| SSL | `continueSSLHandshaking`, `removeKnownSSLCertificate`, `removeAllKnownSSLCertificates` |
| File input / autofill | `chooseFileResponse`, `autofillTextField` |
| Selection / focus | `requestSelectedText`, `focusNextField`, `focusPreviousField` |
| Misc | `applicationSwipeInEvent`, `applicationWindowGroup`, `automationLog`, `captureContents`, `captureObfuscatedContents`, `convertIDNtoReadableStringByLanguage`, `savePage` |

`applicationWindowGroup` is answered by the Brochure host, not the engine.

## 3. Event bus

Native events emitted by our engine: **29**

```text
Created, Destroyed, Focus, DocumentLoadStarted, DocumentLoadCommitted,
DocumentLoadFinished, DocumentLoadFailed, LocationChange,
PropertyCanGoBackEvent, PropertyCanGoForwardEvent, PropertyLoadProgressEvent,
PropertyLocationEvent, PropertyTitleEvent, PropertyViewportEvent,
PropertyVisibleEvent, PropertySecurityInfoEvent, PropertyFaviconEvent,
PropertyCurrentContextEvent, JavaScriptResult, ContextMenuRequestEvent,
ContextMenuCancelEvent, DialogRequested, DownloadRequest, DownloadProgress,
DownloadFinished, FindString, KeyboardRequestedEvent, OpenWindow, CloseWindow
```

The chrome listens to **245** event names. The 216 not emitted include
shell-internal bus events (emitted by `browser.js` itself) plus these engine
events that still matter:

| Group | Missing engine events |
|---|---|
| Navigation / network | `NavigationRequestedEvent`, `NetworkError`, `SSLHandshakingFailed`, `MixedContentDetected`, `LocationChanging`, `ProcessCrash` |
| Menus / selection | `ContextMenuCallback`, `ContextMenuCallbacksSupported`, `ONMSelectionEvent`, `SelectionChanged`, `TouchHoldReleased` |
| Form / input | `FormAutofillRequestEvent`, `FormAutofillCancelEvent`, `FormControlEvent`, `InputNotificationFocusEvent`, `InputNotificationKeyEvent`, `PropertyTSMVisibleEvent`, `ChooseFile` |
| Window / media | `FullScreenEnter`, `FullScreenExit`, `FullScreenVideoStarted`, `FullScreenVideoEnded`, `RequestExitFullScreen`, `RequestExitFullScreenOrSeek` |
| Permissions | `GeolocationPermissionRequest`, `UserMediaRequest`, `NotificationPermissionRequest`, `NotificationPermissionCheck`, `NotificationShow`, `NotificationCancel` |
| Misc | `CaptureContents`, `ContentRendered`, `InvokeRequestEvent`, `StringResponse`, `ProtocolHandler`, `AddSearchProviderRequest`, `UnknownProtocol`, `UnhandledKeyInput`, `UnhandledGamepad`, `MouseTriggerBoxEvent`, `PointerEdgeEvent`, `PointerLockEvent`, `ShutterEnabledEvent`, `ShutterClickEvent`, `TTSStateEvent`, `PropertyScreenReaderEnabledEvent`, `PropertyFileSystemAPISandboxedEvent`, `ScrollTriggerBoxDirectionChanged` |

## 4. What WPE gives vs what the WebView layer must provide

| Need | WPE | Brochure WebView layer |
|---|---|---|
| Rendering, JS, DOM, network, storage | yes | - |
| `webview.*` API | no | engine service, 122/149 |
| Native event bus | no | engine service, 29 native events |
| Screen window hosting | no | BB10 platform backend |
| Input routing (touch/keyboard) | no | host + engine dispatch |
| Virtual keyboard | no | host |

## 5. Priorities

1. `JavaScriptResult`, `NavigationRequestedEvent`, `NetworkError`,
   `SSLHandshakingFailed`, `ProcessCrash`.
2. Context-menu callback handshake and `ChooseFile`.
3. SSL certificate info and security UI.
4. `captureContents` (tab thumbnails).
5. Animated scrolling, TTS and notifications (optional).

## 6. Note

Our own Brochure UI uses only a subset: view create/destroy/geometry/visible/
zorder/active, load/back/forward/reload/stop, find, dialog and context-menu
responses, downloads and popup URL. The full 149-method surface only matters
while the stock `browser.js` is the controller.
