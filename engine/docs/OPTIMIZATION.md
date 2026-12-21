# Hardware optimization pass (Classic)

Target: BlackBerry Classic (MSM8960, dual-core Krait 1.5 GHz, Adreno 225,
2 GB RAM, 720x720, ARMv7-A with NEON, softfp ABI).

Applied 2026-12-14. Each item lists what was done and how it was verified.

## 1. Build flags

| Item | Status |
|---|---|
| NEON | Already enabled. The `bb10-cxx20` driver targets `cortex-a9` with `+neon`, VFPv3-D16 and the soft-float ABI (checked with `bb10-clang -###`). No change needed. |
| `-mthumb` | Already in `CMAKE_C_FLAGS` / `CMAKE_CXX_FLAGS`. |
| `-O2` vs `-O3` | The tree is configured `CMAKE_BUILD_TYPE=Release`, and CMake appends `-O3 -DNDEBUG` after the cached `-O2`, so the effective optimization is `-O3`. |
| LTO | ThinLTO is viable in a small link probe, but the full WPE build did not complete: it was interrupted during generated-header work, before the WPE C++ compile/link phase. No ThinLTO runtime was produced or shipped. The standard build directory remains non-LTO; a separate partial `wpe-2.54.4-thinlto` directory contains only configure/generated state. |
| Feature trimming | Most heavy features were already off: video, audio, WebRTC, MSE/EME, WebGL, PDF, media capture, notifications, geolocation, gamepad, XSLT, accessibility, sandbox. `WEB_CRYPTO` stays on (web pages use `crypto.subtle`), `SHAREABLE_RESOURCE` and `DARK_MODE_CSS` are small. |

## 2. JavaScriptCore tuning

The wrapper sets these in the engine environment unless the launcher overrides
them:

- `JSC_gcMaxHeapSize=67108864` (64 MB): requests GC when allocations in a
  collection cycle exceed 64 MB. This is a collection trigger, **not** a hard
  cap on total JS heap size.
- `JSC_maxHeapSizeAsRAMSizeMultiple=0`: no heap-size multiple of system RAM.

The engine also configures `WebKitMemoryPressureSettings` for the network
process: 512 MB limit, conservative 0.45, strict 0.6, 5 s poll, so it drops
caches and collects earlier instead of letting the kernel reclaim pages.

## 3. Memory

- **Runtime staged in RAM.** The wrapper copies `native/engine` (~102 MB) to
  `/dev/shmem/browser2026-engine` and starts the engine from there. `/dev/shmem`
  is RAM-backed; this avoids direct executable/library page-ins from the app
  package on eMMC, but costs about 102 MB of RAM and **does not prevent all
  page-I/O or rule out an eMMC/kernel fault**. The incident record confirms a
  WPEWebProcess in this RAM-staged path was active at the latest kernel reset.
- **Tab cap.** The engine refuses more than 3 views (`BB10_ENGINE_MAX_VIEWS`).
  Verified: the 4th create returns `ERR max views`.
- **One shared WebProcess** is the default again; multi-process is opt-in with
  `BB10_WEBKIT_MULTI_PROCESS=1`.
- **Low-memory guard.** `create` and `loadURL` return `ERR low memory` below
  128 MB free.

## 4. Rendering

- CPU Skia at 720x720 was already the path (no accelerated compositing).
- The one-pixel "force a repaint" resize on `setVisible` now runs on idle, so
  the stock chrome's synchronous `webview.setVisible` call is not blocked by
  layout/paint.

## 5. Process and lifecycle

- Engine parent-PID watchdog: the engine exits when its app process exits.
- Initial navigations are serialized across views.
- Views hidden by the shell are not painted (`setVisible(false)`).
- Installer/launcher no longer kill system-wide WebKit processes.

## Concurrency fixes

Two data races were removed while doing this pass:

- Pointer events are now dispatched on the main loop (they were delivered
  from a `screen_get_event` thread that also touched the view table).
- Each view's input thread owns a stop flag; `view_destroy` sets it instead of
  the thread reading the shared view table.

## Measured results

| Metric | Before | After |
|---|---|---|
| Bar | 55 MB | 46 MB |
| Engine package | 142 MB | 102 MB |
| `libWPEWebKit` | 100 MB | 59 MB |
| WebProcesses for 3 tabs | 3 | 1 |
| MemFree, 3 tabs loaded | not measured | ~1.09 GB |
| Reload stress (3 tabs x 4 rounds) | reset on `bb10wireless` | passed once on `bb10webkit`, but not a stability guarantee |
| Second-tab reload on `bb10wireless` | kernel reset | reset again on 2026-12-14; see `INCIDENT-2026-12-14.md` |

Do **not** describe the engine as stable on `bb10wireless`. The 2026-12-13 and
2026-12-14 kernel resets and the `vm_pageio` evidence are documented in
`INCIDENT-2026-12-13.md` and `INCIDENT-2026-12-14.md`. The optimizations lower
some memory and eMMC traffic, but have not established a fix for the kernel
fault or ruled out failing storage.
