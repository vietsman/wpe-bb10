# Brochure

A modern browser for BlackBerry 10, built around **WPE WebKit 2.54.4** and the
`bb10-cxx20` toolchain.  Brochure keeps the stock BB10 browser shell
(`weblauncher` + `chrome/`) and replaces the 2013 WebKit page view with a new
engine process.  It installs beside the stock Browser as
`ca.brewberry.brochure` and appears as **Brochure**.

## Layout

| Path | What |
|---|---|
| `engine/` | the new WPE WebView engine: 2.54.4, JIT on, Screen backend, control protocol. Start at `engine/README.md`; current continuation is `engine/docs/LUMINA-CONTINUE.md`. |
| `brochure-browser/` | the Brochure app (BB10 Cascades host, WPE-rendered UI, bar build/install) |
| `WEBKIT-UPGRADE-PLAN.md` | the stock-shell replacement plan and estimates |
| `docs/engine-swap.md` | the separate-engine + `bridge.js` integration design |
| `WebKit-BB10/` | BlackBerry's 2013 WebKit 537.35 source, the ABI and QNX-platform reference |
| `android/lumina/` | **Lumina**: the BB10 chrome ported to Android (LineageOS 19.1 target, system WebView); continuation hand-off in `docs/LUMINA-CONTINUE.md` |
| `analysis/` | extraction of the stock `chrome/browser.js` `webview.*`/RPC contract and the stock native REA findings |
| `sys.browser.*` | extracted stock browser packages |
| `work/` | scratch/contract notes |

## Current state

- Engine: WPE WebKit 2.54.4 builds and runs on the Classic; JIT is enabled and
  measurably faster than the C loop.
- App shell: Brochure is a **single self-contained bar** (~55 MB).  It
  bundles the WPE engine/runtime under `native/engine` and starts the engine as
  the app’s own uid; no root runtime or separate deployment is needed.
- Input: page touches reach WPE through a per-view Screen touch session; the
  app-process interposer forwards chrome-process touches and keys over UDP.
- Keyboard: editable focus drives the BB10 virtual keyboard and WPE key events.
- Remaining gaps: dialog/context-menu/download/popup events and some TLS/security
  UI; the page slide is not frame-synced with the stock tabbar animation.

The stock-native REA study (why `argv[0]` must be `weblauncher`, how the stock
touch session is created, and the `webview.*` dispatch table) is in
`analysis/stock-browser.md`.
