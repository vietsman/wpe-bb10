# BB10 WebView engine

The WebKit engine that powers **Lumina**: **WPE WebKit 2.54.4**, built with
`bb10-cxx20` (clang 19 / libc++ 19 / C++20), with **JIT enabled**.

This is the engine component, not a browser UI. It is a separate process from
`weblauncher`/Cascades and exposes a small WebView control protocol. The first consumer is
Lumina's stock-shell swap (`../docs/engine-swap.md`); Cascades apps can use it later
through the same process boundary.

## Decisions

| Decision | Value |
|---|---|
| Engine | WPE WebKit **2.54.4** (current stable; WPEPlatform is stable/default) |
| Compiler/runtime | `bb10-cxx20` v19.1.7-6, clang 19, libc++ 19, C++20 |
| JavaScript | **JIT on** (`ENABLE_JIT`, `ENABLE_C_LOOP=OFF`; baseline JIT only, DFG/FTL off on 32-bit) |
| Platform layer | custom `WPEDisplayBB10` (`Screen` + EGL/GLES2 + `WPEBufferSHM`), no Wayland/DRM |
| Frames | software/SHM first, CPU blit into a Screen buffer; GPU path later |
| Network | libsoup3 + glib-networking/OpenSSL 3.5.7, bundled CA roots (no curl backend in WPE) |
| Process model | engine process (`bb10-engine`) + one shared `WebKitWebProcess` + `WebKitNetworkProcess`; sandbox off.  Single-process only: the wrapper and engine force it and ignore `BB10_WEBKIT_MULTI_PROCESS`. |
| v1 media | video/audio/WebGL/WebRTC/MSE/EME/DRM/PDF off |
| UI integration | Screen child window in the shell's window group; input via Screen/BPS; VKB via `WPEInputMethodContext` |

## Why 2.54 and not 2.52

2.52 + Cairo/TextureMapper is smaller, but 2.54 is the current stable series, removes the
Cairo/Pixman port, makes WPEPlatform stable, and has the Skia compositor. The binary is
larger; the port and the upstream story are smaller. JIT is enabled explicitly because the
WebKit defaults treat QNX as the `else()` branch and build the C loop.

## Gates

| Gate | Pass condition |
|---|---|
| **G0 JSC JIT** | `jsc` 2.54.4 with JIT builds for BB10 and JIT-on is measurably faster than JIT-off on the Q10; executable mappings work |
| G1 deps + headless WPE | GLib, libsoup3, ICU, fonts, SQLite build; WPE renders a local page headless to PNG on the phone |
| G2 Screen backend | `WPEDisplayBB10` puts a page into a Screen window in the shell group; touch, keys, VKB, z-order, hole correct |
| G3 WebView protocol | create/load/geometry/back/forward/title/url/progress work against the stock shell; events over the bridge |
| G4 fidelity/perf | TLS, dialogs, downloads, context menu, find-in-page; scrolling/typing measured on Q10 and Classic |

G0 is the cheap kill switch: if JSC's JIT cannot get executable memory or crashes on QNX,
the engine line needs rethinking before the dependency port.

## Build

```sh
scripts/dev.sh build          # bb10-wpe-dev image = bb10-cxx20 + host build tools
scripts/dev.sh start          # persistent container, mounts .cache/{prefix,src,build}
scripts/dev.sh shell          # then run scripts/build-icu.sh, scripts/build-jsc.sh
```

Artifacts land in `build/` (`jsc`, ICU data if used). The build needs ~15 GB free for the
JSC gate; the full WPE build needs considerably more.

## Layout

| Path | What |
|---|---|
| `docker/Dockerfile.dev` | toolchain image plus ninja/ruby/gperf/unifdef/bison/flex/pkg-config |
| `scripts/dev.sh` | build/start/shell/stop the persistent build container |
| `scripts/build-icu.sh` | ICU 76.1, host tools + BB10 cross build into `/opt/bb10-wpe` |
| `scripts/build-jsc.sh` | JavaScriptCore-only 2.54.4 with JIT, target `jsc` |
| `scripts/push-jsc.sh` | copy/run `jsc` on the phone over root SSH (host not configured yet) |
| `tests/jit-smoke.js` | JIT-on/JIT-off timing smoke test |
| `patches/` | WPE 2.54.4 QNX JIT patches, with the WebKit-BB10 mapping |
| `../docs/engine-swap.md` | stock-shell/engine integration design (Lumina) |

## Status

- [x] M1 probe: anonymous RWX mappings, `mprotect(RX)`, `msync(MS_INVALIDATE_ICACHE)` and Thumb2 code all run on the Classic (`docs/m1-jit-probe.md`)
- [x] ICU 76.1 cross build runs on the phone (`tests/icu-test.cpp`)
- [x] G0: JSC 2.54.4 baseline-JIT build on BB10 — built, runs on the Classic
- [x] G0: JIT-on measurably faster than JIT-off (fib 3.6 s vs 8.4 s; harness `tests/jit-stress.js`)
- [x] G1: dependency stack + headless WPE (2.54.4 runs on the Classic)
- [x] G2: `WPEDisplayBB10` draws pages in Screen child windows
- [x] G3: WebView protocol / stock-shell bridge (Lumina boots)
- [ ] G4: fidelity (input on device, keyboard, dialogs, downloads, menus)
