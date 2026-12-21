# Stock BB10 engine optimization inventory (golden baseline)

Source: `work/WebKit-BB10` (BlackBerry WebKit 537.35, BB10_2_1 branch,
`ef835e59b`), plus `libwebkitplatform.so.0.1` observations.
Purpose: list what the stock engine/browser does for performance so the WPE
port can match it deliberately instead of guessing.

## A. JavaScript engine (JSC)

The 2013 JSC treats 32-bit ARM (`JSVALUE32_64`) as a fully supported target.

| Optimization | Evidence | Status in our WPE build |
|---|---|---|
| LLInt interpreter | `ENABLE_LLINT ON` in `Source/cmake/OptionsBlackBerry.cmake` | Enabled |
| Baseline JIT, every bytecode | `ENABLE_JIT ON` | Enabled, but functions containing `op_put_by_val` are excluded (patch 0025) |
| DFG optimizing JIT | `ENABLE_DFG_JIT ON` in the same file | **Disabled** (`ENABLE_DFG_JIT=OFF`) |
| Typed-array element access in JIT | DFG typed-array code (4 DFG files reference `TypedArray`) | **Disabled** for 32-bit (patches 0023/0024) |
| 32-bit register/CCallingConvention support | `JSVALUE32_64` used across JSC; JITStubs has dedicated 32-bit sections | Partially removed upstream; baseline JIT needed patches 0011-0025 |

2013 vs 2026 scale: the 2013 DFG is 124 files; the 2026 DFG is 312 files.
The 2013 JSC had far less 64-bit-assuming code to port, which is why DFG on
32-bit was viable then and is a major project now.

Measured on the Classic (our 2.54 baseline-JIT build, patched):

```
typed-array-int32:     28273 ms
typed-array-float64:   23899 ms
array-indexed-store:   1276 ms
object-indexed-store:  2439 ms
string-ops:              27 ms
```

The typed-array numbers are dominated by the disabled inline paths.

## B. Rendering and compositing

| Optimization | Evidence | Status in our WPE build |
|---|---|---|
| GPU accelerated compositing (GLES2) | `ENABLE_GLES2` enables `ENABLE_3D_RENDERING`, `ENABLE_ACCELERATED_2D_CANVAS`, `ENABLE_CSS_FILTERS`, `ENABLE_WEBGL` in `OptionsBlackBerry.cmake` | **Off**: `eglGetDisplay` failed in our process, CPU Skia only |
| Tiled backing store with tile pool | `WebKitSupport/BackingStoreTile.*`, `SurfacePool.*`, `TileIndexHash.h`, `Api/BackingStore.cpp` (425 optimization-related hits) | Single SHM buffer per view, full-frame post |
| Blit on idle | `BackingStore::blitOnIdle()` | Not implemented |
| Suspend/resume screen and geometry updates | `BackingStorePrivate::suspendScreenUpdates()`, `resumeScreenUpdates()`, `suspendGeometryUpdates()` | Not implemented |
| Quality reduction while scrolling/zooming | `setScrollingOrZooming()` | Not implemented |
| Repaint throttling | `ENABLE_REPAINT_THROTTLING ON` | Check WPE defaults |
| Image decoder down-sampling | `ENABLE_IMAGE_DECODER_DOWN_SAMPLING ON` | Check WPE defaults |
| Discard rectangles | `setDiscardRects()` in the platform window layer | Not implemented |

Note: the stock browser uses the GPU, so `EGL` must be usable inside a
Qnx/WebKit app. Our `eglGetDisplay` failure is likely a native-display/usage
detail of our process, not a platform limit. Revisiting EGL is the largest
potential rendering win.

## C. Scrolling, zoom and viewport

- Smooth scrolling (`ENABLE_SMOOTH_SCROLLING ON`), accelerated overflow
  scrolling (`ENABLE_ACCELERATED_OVERFLOW_SCROLLING ON`).
- Viewport reflow and fixed reported size (`ENABLE_VIEWPORT_REFLOW`,
  `ENABLE_FIXED_REPORTED_SIZE`).
- Animated zoom and window movement through Screen window animations
  (`windowAnimations.*`), driven by `jsScreenWindowHandle`.
- Fast mobile scrolling exists but is OFF by default in this port.

## D. Text, fonts, images

- HarfBuzz shaping plus the OpenType sanitizer (`WTF_USE_OPENTYPE_SANITIZER`).
- Text autosizing (`ENABLE_TEXT_AUTOSIZING ON`).
- Font cache on the writable volume; font repository on `/base`.
- Deferred/down-sampled image decoding and decoded-image discarding.

## E. Networking

- libcurl-based network stack in `libwebkitplatform` (7.24 + OpenSSL 1.0.1i in
  the stock build), with disk cache and page cache.
- Our WPE build uses libsoup3 + glib-networking/OpenSSL 3.5.7, HTTP/2 through
  nghttp2, TLS 1.3. Networking is already newer than stock.

## F. Process model and IPC

- Stock is WebKit1: the page engine, chrome and platform all live in one
  process. Direct calls, no serialization, no IPC buffers, no separate
  WebProcess/NetworkProcess.
- Our WPE build is WebKit2: engine + WebProcess + NetworkProcess, with QNX
  datagram IPC (patch 0034) and one shared WebProcess (patch 0045).

## G. Memory and lifecycle

- Page cache, memory pressure handler, hidden-page DOM timer throttling,
  background tab throttling.
- Backing-store memory accounting and release (`acquireBackingStoreMemory`,
  `releaseOwnedBackingStoreMemory`).

## H. What is realistically portable to WPE 2.54

High value, moderate risk:
1. Typed-array inline paths for 32-bit (fix the bogus stub address).
2. JIT for functions containing `op_put_by_val` (fix the indexed-store bug).
3. Damage-rectangle copy/post in `WPEToplevelBB10::render_buffer`.
4. Blit-on-idle / suspend-resume of Screen updates.
5. Hidden-tab throttling that does not unmap the WPE view.

High value, high risk:
6. Re-enable the DFG JIT for 32-bit (the stock baseline has it; modern JSC
   would need a serious 32-bit DFG port).
7. GPU/EGL compositing inside a Qnx/WebKit app (the stock browser proves it is
   possible; our process currently fails at `eglGetDisplay`).

Not portable:
8. WebKit1 single-process model (we reduce it with patch 0045).
9. The stock Screen window/animation integration (belongs to
   `libwebkitplatform`; only the drop-in shim can inherit it).

## I. Suggested priority for this conversation

1. JS: typed-array ICs and `put_by_val` JIT (benchmarked above, big visible
   wins).
2. Rendering: damage rectangles, blit-on-idle, hidden-tab throttling.
3. Investigate EGL/GPU compositing feasibility.
4. DFG-on-32-bit evaluation only after 1-3.

## J. Progress log (2026-12-19)

### J.1 Method correction: the earlier benchmarks ran the LLInt

`Options::jitEnabledByDefault()` is `isAddress64Bit()`, so on 32-bit QNX
`useJIT` defaults to **false**. The engine and `jsc` therefore run the LLInt
unless `--useJIT=true` (or `JSC_useJIT=1`) is passed. The 28 s typed-array
numbers in section A were LLInt numbers; remove the "disabled inline paths"
interpretation.

Measured with the unguarded private build (`jsc-noguards`, patches 0023-0025
reverted):

```
fib(30), useJIT default (false): 4444 ms
fib(30), --useJIT=false:         4511 ms
fib(30), --useJIT=true:          1896 ms     <- real JIT
```

So enabling the JIT at runtime is itself a 2.3x JS win, independent of any IC
work.

### J.2 With the JIT really on, indexed accesses crash

Tiny cases (`jsc-case-{taRead,arrRead,taWrite,arrWrite}.js`), run with
`--useJIT=true --useBaselineJIT=true --thresholdForJITAfterWarmUp=1`:

```
taRead   SIGSEGV ip=0x00040000
arrRead  SIGSEGV ip=0x00000020
taWrite  SIGSEGV ip=0x00040000
arrWrite SIGSEGV ip=0x00000020
```

Plain arrays and typed arrays, reads and writes, all jump to a bogus address.
Arithmetic code (fib) works. So the 32-bit baseline JIT's indexed-access
(by-val) path is broken, not only typed arrays.

### J.3 Hypothesis tested: handlerGPR clobbered

`InlineCacheCompiler::makeDefaultScratchAllocator()` locked
`GPRInfo::handlerGPR` only when `useHandlerIC()`. On ARMv7
`handlerGPR = r9`, and a scratch allocation could clobber it before
`emitDataICJumpNextHandler()`.

Locking `handlerGPR` unconditionally was built and tested: the crashes are
unchanged. Hypothesis rejected; keep the lock only if it later proves correct
for other reasons.

### J.4 Build setup for experiments

Private hardlinked source tree `/cache/src/wpewebkit-jsopt` and build
`/cache/build/jsc-jsopt` (JSCOnly, JIT on, DFG off) keep experiments out of the
shared tree. Host copies: `engine/build/jsc-noguards`, `jsc-handlerlock`.

### J.5 Where the indexed-access crash comes from (instrumented trace)

With `--useJIT=true` the handler object of a by-val `PropertyInlineCache`
(`InlineCacheHandler`, 64 bytes, `HandlerPropertyInlineCache`, 88 bytes) is
corrupted during `operationPutByValSloppyOptimize`:

```
putstep entry                 next=00000000 call=02769701 jump=02769701
putstep after-consider-generic next=00000002 call=02769701 jump=02769701
putstep after-repatch-array    next=00000042 call=00000020 jump=02769701  <- corrupted
```

The call target then becomes `0x20` and the next dispatch (`ldr r6,[r9,#12];
blx r6`) faults at PC 0x20. A one-shot watchpoint (mmap a read-only copy of the
handler and resume after the fault) caught the writer at a store to
handler+8 inside `operationPutByValSloppyOptimize`, and the trace localized it
to the `repatchArrayPutByVal` -> `tryCacheArrayPutByVal` ->
`PropertyInlineCache::addAccessCase` path. The written pair has the shape of a
structure ID and a property offset (e.g. 0x42/0x20), i.e. an inline-cache or
megamorphic cache entry lands inside the handler object. The exact store is
not yet identified.

Reproduction files: `engine/tests/jsc-case-{taRead,arrRead,taWrite,arrWrite}.js`.
Instrumentation helpers: `engine/shim/instrument-*.py`. Private tree/build:
`/cache/src/wpewebkit-jsopt`, `/cache/build/jsc-jsopt`. Deployed debug
binaries: `engine/build/jsc-debug*`, `jsc-noguards`.

### J.6 Current JS status

- `useJIT` defaults to false on 32-bit; the engine runs the LLInt.
- Enabling the JIT is a 2.3x win on arithmetic (`fib(30)` 4.4 s -> 1.9 s) but
  crashes every indexed access (array and typed array, load and store).
- Patch 0025 (skip functions with `put_by_val`) and patches 0023/0024 (typed
  array ICs) are still needed until the handler corruption is fixed; they do
  not protect array `get_by_val`, which also crashes with the JIT on.
- Next: identify the exact store in the `addAccessCase`/`compile` path, compare
  the handler layout and writes with the 2013 stock engine, and decide between
  fixing the 32-bit handler IC or forcing the older repatching IC for the
  baseline JIT on 32-bit.

### J.7 Root cause found: ArrayProfile argument receives the handler

Argument dump at the by-val slow operation:

```
put args pc=10006b0 handler=e62fc0 profile=e62fc0 ...
```

`profile` and `propertyCache->firstHandler()` are the **same pointer**. The
C++ slow operation then calls `profile->computeUpdatedPrediction(...)`, which
writes a structure ID and offset into the `InlineCacheHandler` object at
offsets +8/+12. That overwrites `m_next` and `m_callTarget`, and the next
dispatch does `ldr r6, [r9, #12]; blx r6` -> jump to 0x20.

So the 32-bit bug is in the baseline JIT slow-path **argument setup** for the
by-val operations (mixed JSValue pairs plus pointer arguments), not in the
handler IC design and not in typed-array codegen. `propertyCache` is passed
correctly while `profile` is not.

Next: fix `CCallHelpers::setupArguments` / the by-val slow-path call sequence
for `JSVALUE32_64` on ARMv7, then re-enable the JIT and remove patches
0023-0025.

### J.8 Register-file collision confirmed (structural)

Printed register assignment for `op_put_by_val` on ARMv7 (JSVALUE32_64):

```
putbyval regs base=1,0 prop=3,2 value=5,4 cache=8 profile=9 handler=9 scratch1=10
```

`profileGPR == handlerGPR == r9`. `preferredArgumentGPR<SlowOperation, 4>()`
walks the ARM register list `r0 r1 r2 r3 r4 r5 r8 r9 r10`; after the three
JSValue pairs and the property cache, the profile lands on `r9`, which
`GPRInfo` reserves for `handlerGPR`. The data-IC dispatch (`ldr r9, [pc,#36];
ldr r6, [r9,#12]; blx r6`) overwrites the profile pointer, the slow-path stub
pokes r9 as the profile argument, and `ArrayProfile::computeUpdatedPrediction`
corrupts the handler.

Register budget on ARMv7 for by-val: r0-r3 arguments, r4-r5 value, r7 frame
pointer, r8 property cache, r9 handler/profile, r10 metadata/scratch, r11
JITData. There is no free register.

Attempted fix: move `handlerGPR` to r6 (unused by the allocator). It fails to
build because `StaticScratchRegisterAllocator` requires every excluded register
to belong to the `GPRInfo` register bank, and r6 is not in it.

Real fix options:

1. Spill `profile` (or `value`) around the dispatch: baseline code pushes it,
   the slow-path stub reads it from a known stack slot, and the frame
   bookkeeping is adjusted. Contained but touches JIT/stub generation.
2. Reduce pinned registers in the by-val design (e.g. avoid the dedicated
   handlerGPR chain for 32-bit; use the older repatching IC).
3. Keep by-val functions on the LLInt (current patches 0023-0025) and only
   JIT other code.
4. Use a JS engine without this constraint (gives up WebKit).

Until one is implemented, `useJIT` must not be enabled globally for by-val
code on 32-bit ARM.

### J.9 DFG-on-32-bit experiment (in progress)

Setup: private tree `/cache/src/wpewebkit-dfg`, build `/cache/build/jsc-dfg`,
configured with `-DENABLE_DFG_JIT=ON -DENABLE_FTL_JIT=OFF -DENABLE_JIT=ON`; the
two upstream `#define ENABLE_DFG_JIT 0` overrides for `JSVALUE32_64`/QNX were
removed in the private tree only.

Progress:

- First build reached 2554/2669 objects and failed with 29 errors, all
  `BaselineJITRegisters` undeclared in `DFGSpeculativeJIT32_64.cpp`
  (missing include; the 32-bit file is not built upstream).
- Added `#include "BaselineJITRegisters.h"`; next failure was 10 errors in
  `DFGSpeculativeJIT.cpp` (the 64-bit implementation compiled on 32-bit).
- Fixed `moveConditionally32` at DFGSpeculativeJIT.cpp:1864 by replacing the
  unsupported `TrustedImm32` then/else overload with a `branch32` +
  `move(TrustedImm32(0))` sequence.
- Remaining 9 errors, all real missing 32-bit DFG code:
  - `stringEqualThunkGenerator` is declared/defined only under `USE(JSVALUE64)`
    (DFGSpeculativeJIT.cpp:7946).
  - `load64`/`store64`/`branch64`/`branchTest64` and 64-bit `jsValueResult`
    in `compileGetCellButterflySlot`, `compilePutCellButterflySlot` and
    `compileArraySortCompact` (DFGSpeculativeJIT.cpp:15797-15851).

Assessment: the modern DFG still contains the 32-bit scaffolding
(`DFGSpeculativeJIT32_64.cpp` compiles once included correctly), but the
JSValue-slot helpers and thunks were removed/64-bit-ified. Each of the 9 errors
needs a real 32-bit implementation (two-word loads/stores, tag-based hole
checks, a 32-bit string-equality thunk). After that, runtime correctness of
the 32-bit DFG is still unproven.

This is the concrete continuation point for the DFG track.

### J.10 DFG JIT enabled on 32-bit ARM (build + device results)

After the fixes in J.9 (BaselineJITRegisters include, moveConditionally32,
32-bit string-equality call, two-word butterfly slots, two-word sort
compact/commit), `jsc` with `ENABLE_DFG_JIT=ON` builds and links for
ARMv7/Thumb2.

Classic results (jsc-dfg, --useJIT=true):

```
jit-stress.js                  stress ok
taRead / arrRead / taWrite     pass (all crashed with baseline JIT only)
typed-array-int32              15293 ms   (was 27963)
typed-array-float64            16135 ms   (was 21918)
array-indexed-store             828 ms   (was 1054)
object-indexed-store           1630 ms   (was 2232)
fib(30)                       ~3980 ms   (no gain; recursive code)
```

With --thresholdForOptimizeAfterWarmUp=1 the micro loop times improve
further (taRead 651 ms, taWrite 667 ms, arrRead 196 ms, arrWrite 107 ms),
but that setting is not a shipping default.

Important: the baseline profile/handler register collision (J.8) is still
present. DFG often optimizes the code before the corrupting slow path is hit,
which is why these tests pass, but that is masking, not fixing, the baseline
bug. Both fixes are needed for stability.

A full WPE build with DFG enabled is running from
`/cache/src/wpewebkit-dfg` into `/cache/build/wpe-dfg`
(`engine/scripts/build-wpe-dfg.sh`).

Reproducible patch: `engine/patches/0046-qnx-arm-32bit-dfg-jit.patch`
(PlatformEnable DFG override, DFGSpeculativeJIT 32-bit fixes,
BaselineJITRegisters include). Build with:
`docker exec -e JLEVEL=4 bb10-wpe-dev bash /engine/scripts/build-wpe-dfg.sh`
(source `/cache/src/wpewebkit-dfg`, build `/cache/build/wpe-dfg`,
`-DENABLE_DFG_JIT=ON`).

Build-environment notes for the DFG WPE build:
- `gdbus-codegen` and `glib-mkenums` live in `/opt/bb10-wpe/bin`; that directory
  must be on `PATH` for the WebCore derived-sources steps.
- `/opt/bb10-wpe/bin/gdbus-codegen` needs the Python `packaging` module, which
  is absent in the container's Python 3.13. A minimal `packaging.version`
  shim in `/tmp/pyshim` plus `PYTHONPATH=/tmp/pyshim` is enough for the
  GLib-version comparison it performs.

### J.11 Baseline JIT fixed for 32-bit by-val (patch 0047)

Root cause (J.7/J.8): on ARMv7 `profileGPR == handlerGPR == r9`, so the data-IC
dispatch destroys the ArrayProfile pointer and the slow path writes profile
data into the handler object.

Fix: on `USE(JSVALUE32_64)`, the by-val slow-path stubs pass a null
ArrayProfile instead of the clobbered register. The operations guard every
profile use with `if (profile)`, so this only loses a repatch hint; it cannot
affect correctness. Patch:
`engine/patches/0047-qnx-arm-32bit-null-array-profile.patch`.

Verified with the unguarded baseline-JIT build (`jsc-nullprofile`,
`--useJIT=true`, patches 0023-0025 reverted):

```
jsc-case-taRead / arrRead / taWrite / arrWrite   all pass
jit-stress.js                                   stress ok
micro: taRead 687 ms, arrRead 227 ms, taWrite 687 ms, arrWrite 122 ms
       (before fix these crashed; earlier baseline numbers 1063/261/1070/155)
bench: typed-int32 18791 ms, typed-float64 16136 ms,
       array-store 806 ms, object-store 1569 ms, string 13 ms
```

Conclusion: patches 0023, 0024 and 0025 are no longer needed once 0047 is
applied. Recommended JSC patch set: 0001-0022, 0026+, 0046 (DFG experiment),
0047; drop 0023-0025.

Caveat: the real ArrayProfile is not updated by the slow path on 32-bit. If
that costs measurable property-cache quality later, save the profile pointer
in a stack slot before the dispatch and reload it in the stub.

### J.12 Runtime JIT default enabled on 32-bit (patch 0048)

`Options::jitEnabledByDefault()` returned `isAddress64Bit()`, so even a JIT
build ran the LLInt unless `--useJIT=true`/`JSC_useJIT=1` was passed. Patch
`0048-qnx-arm-32bit-usejit-default.patch` returns true for
`OS(QNX) && CPU(ARM_THUMB2)`.

Verified on the Classic with the baseline-JIT build (`jsc-usejit`, no flags):

```
fib(30) default:      2584 ms
fib(30) --useJIT=false: 3342 ms
jsc-case-{taRead,arrRead,taWrite,arrWrite}: all pass by default
```

The default now uses the JIT. DFG verification with 0048 is pending the
`jsc-dfg` rebuild.

DFG verification with 0048 (jsc-dfg, no flags, bb10old):
```
fib(30) 2706 ms; jsc-case-* all pass; jit-stress ok
```
The JSC table is complete: JIT default on, baseline by-val fixed, DFG working,
typed-array and put_by_val paths enabled. FTL remains off (not possible on
32-bit).

### J.13 Full engine build with DFG + baseline fixes (2026-12-19)

`/cache/build/wpe-dfg` completed: `libWPEWebKit-2.0.so.1.11.7`,
`WPEWebProcess`, `WPENetworkProcess` (1210/1210 targets), built from
`wpewebkit-dfg` with patches 0046, 0047 and 0048 and with 0023-0025 reverted.

Deployed to `bb10old` (Chrome10 is installed there) and tested through the
engine HTTP API:
- `https://example.com/` loads to progress 1.0 with title "Example Domain".
- A data: URL running 5,000,000 Int32Array reads returned the exact expected
  `249997500000` (checked with executeJavaScript), so the DFG-enabled engine
  executes typed-array code correctly.
- Views were destroyed afterwards; no engine crash.
- `loadHtml` still stalls at progress 0.1 in this setup (pre-existing issue,
  unrelated to DFG); `loadURL` works.

Build environment notes: host GLib tools (`glib-mkenums`, `gdbus-codegen`,
`glib-compile-resources`, `xmllint`) are required; the container's Python needs
the `packaging` module for gdbus-codegen (a minimal shim works).

### J.14 GPU compositing: EGL works with the BB10 graphics environment

Reverse engineering of the stock platform (`stock-libwebkitplatform.so`):
`BlackBerry::Platform::Graphics::initialize()` calls
`eglGetDisplay(EGL_DEFAULT_DISPLAY)` (native display 0) and exits if it fails;
`eglDisplay()` just returns the cached handle. There is no special native
display handle.

The blocker was the process environment. An SSH-started engine does not get
the variables the BB10 app launcher sets. A probe (`tools/bb10-egl-probe.c`)
on the Classic:

```
plain:        eglGetDisplay = EGL_NO_DISPLAY, error 0x3001
GRAPHICS_ROOT=/base/usr/lib/graphics/msm8960 ADRENO=A225:
              EGL 1.4 Qualcomm
              GL vendor=Qualcomm renderer=Adreno (TM) 225
              OpenGL ES 2.0, eglCreateWindowSurface/Context OK, glClear OK
```

Changes in progress:
- `WPEDisplayBB10::getEGLDisplay` now calls `eglGetDisplay(EGL_DEFAULT_DISPLAY)`
  instead of always erroring.
- Patches 0042 (compositing preference off on QNX) and 0043 (WPE preferences
  force it off) are reverted in the experimental tree.
- `run-engine-service.sh` gains `BB10_GPU=1`, which sets `GRAPHICS_ROOT` and
  `ADRENO` (with overrides) and stops setting
  `WEBKIT_SKIA_ENABLE_CPU_RENDERING=1`.

The GPU-enabled WPE build is running; on-device verification is pending.

### J.15 GPU bring-up findings (continued)

- Runtime must set `GRAPHICS_ROOT=/base/usr/lib/graphics/msm8960` and
  `ADRENO=A225` (Classic) for `eglGetDisplay(0)`; otherwise it returns
  `EGL_NO_DISPLAY` with `0x3001`.
- The WebProcess must use `PlatformDisplayDefault`; the surfaceless path is
  unsupported on BB10 (patch 0049).
- The Adreno EGL driver dlopens `libGLESv2.so.2`, but the device ships
  `libGLESv2.so.1`. Create `libGLESv2.so.2 -> /base/usr/lib/libGLESv2.so.1` in
  the runtime library directory (and `libEGL.so.2` if requested).
- `libGLESv2` then needs libEGL symbols (`_egl_tls`, `_egl_default_context`,
  `_glesGetProcAddressProc`, ...). Epoxy loads libEGL with `RTLD_LOCAL`, so the
  engine/WebProcess now `dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL)` before
  EGL initialization.
- Deployment pitfall: the runtime keeps three separate copies
  (`libWPEWebKit-2.0.so`, `.so.1`, `.so.1.11.7`). The loader uses the SONAME
  `.so.1`; replacing only `.so.1.11.7` silently keeps the old library.
  Always replace all three (or use real symlinks).

### J.16 Skia GPU context on BB10

After EGL brought up a 1.4 display with the Adreno 225, the WebProcess crash
moved into Skia: `GrContext_Base::maxSurfaceSampleCountForColorType` was
called on a null `GrDirectContext`.

Trace:
```
GLDisplay: eglInitialize=1 1.4 err=0x3000
GLDisplay: extensions=...
SkiaGLContext: glContext=... makeCurrent=1 err=EGL_SUCCESS
skiaGLInterface: interface=... standard=2 extInit=1
SkiaGLContext: interface validate=0
SkiaGLContext: grContext=0
```
`GrDirectContexts::MakeGL()` returns null because `GrGLInterface::validate()`
fails: at least one of the ~200 GL entry points Skia requires is missing from
the interface. A generated checker (`bb10ReportMissingGLFunctions`, built from
Skia's `GrGLInterfaceAutogen.cpp`) now prints exactly which functions are
missing. `libGLESv2.so.1`/`.so.2` are also loaded `RTLD_GLOBAL` before the
interface is created, and `libEGL` is preloaded `RTLD_GLOBAL`.

### J.17 GL interface resolution on BB10

The epoxy-built `GrGLInterface` (`GrGLInterfaces::MakeEpoxyEGL()`) leaves 81
entries null on the Adreno 225, including core ES2 functions such as
`fGetFloatv`, so `GrGLInterface::validate()` fails and
`GrDirectContexts::MakeGL()` returns null (later dereferenced in
`GrContext_Base::maxSurfaceSampleCountForColorType`).

Attempts and results:
- Preloading `libEGL.so.1` + `libGLESv2.so.1` with `LD_PRELOAD`: the engine
  aborts in `libEGL` (`eglStopApiTraceQNX` region), because libEGL is loaded
  before its Screen/driver initialization order. Preloading `libGLESv2` alone
  fails with unresolved `_egl_tls` / `_egl_default_context`.
- The QNX loader accepts colon-separated `LD_PRELOAD` names; space-separated is
  treated as one library name.
- The resolver that works is `eglGetProcAddress` plus a `dlsym(RTLD_DEFAULT)`
  fallback: a probe using it resolves all core functions and only misses
  extension entry points that the driver does not provide.

Current change: on QNX, `skiaGLInterface()` builds
`GrGLMakeAssembledGLESInterface(nullptr, bb10GetGLProc)` with that resolver
instead of the epoxy interface.

### J.18 Skia GPU context working on the Adreno 225

After switching QNX to `GrGLMakeAssembledGLESInterface()` with an
`eglGetProcAddress` + `dlsym` resolver, the WebProcess log shows:

```
SkiaGLContext: makeCurrent=1 err=EGL_SUCCESS
SkiaGLContext: interface validate=1 standard=2
SkiaGLContext: grContext=257050
```

So EGL 1.4 initializes, the GLES2 context is current, the interface validates
and Skia creates a real `GrDirectContext`. `https://example.com/` loads to
progress 1.0 with the title "Example Domain" and the WebProcess survives.

Still open: presentation of accelerated frames to the Screen window. With
accelerated compositing enabled, `WPEToplevelBB10::render_buffer` is no longer
called (`renderCount` stays 0) and the Screen window's `SCREEN_PROPERTY_VISIBLE`
stays 0, so nothing is shown on screen yet. The next step is tracing the
accelerated buffer path (`WEBKIT_DEBUG=Compositing`, buffer types delivered to
`WPEViewBB10`) and adding GPU-buffer presentation to the BB10 toplevel.

### J.19 Accelerated presentation: current blocker

With accelerated compositing enabled the Screen window is made visible
(`screen_set_window_property_iv(VISIBLE)` returns 0, readback 1, buffers
created), but `WPEViewBB10::render_buffer` is never called (`renderCount` stays
0). `WEBKIT_DEBUG=Compositing` produced no output.

`AcceleratedBackingStore::frame()` receives renderer buffers and then calls
`wpe_view_render_buffer`; no frame arrives at the backing store, so the
renderer is not delivering buffers to the UI process. The likely pieces to
implement in the BB10 backend are the preferred-buffer-format advertisement
(`WPEToplevelClass::get_preferred_buffer_formats` /
`WPEDisplay::get_preferred_buffer_formats`) and the accelerated surface buffer
path, or enabling the GPU process. Until then the compositor has nothing to
present to the Screen window.

### J.20 Presentation diagnostics

- `WPEToplevelBB10::set_visible` now logs the Screen return code, the
  read-back value and whether buffers exist. Result on the device:
  `set visible rc=0 readback=1 buffers=1` - the Screen window can be made
  visible once buffers exist.
- `WPEDisplayBB10` now implements `get_preferred_buffer_formats` advertising
  ARGB8888/XRGB8888 rendering formats, so the renderer can negotiate a
  shared-memory transport with the UI process.
- `WPEViewBB10::render_buffer` logs the incoming buffer type, to distinguish
  "no frame at all" from "frame of an unsupported type".

Update: adding `WPEDisplayBB10::get_preferred_buffer_formats`
(ARGB8888/XRGB8888 rendering formats) did not change the result -
`renderCount` is still 0 and no buffer reaches `WPEViewBB10::render_buffer`,
while the Screen window is visible (`set visible rc=0 readback=1 buffers=1`).
The renderer is still not delivering frames to the UI process. Next options:
enable the GPU process, or trace the coordinated-graphics buffer allocation
in the WebProcess.

### J.21 Enabling the GPU process

Since accelerated frames were not delivered with in-process GPU handling,
`ENABLE_GPU_PROCESS` was turned on for the DFG build
(`scripts/build-wpe-dfg.sh`) and the build was reconfigured with
`cmake -DENABLE_GPU_PROCESS=ON`. Targets `WebKit WebProcess GPUProcess` are
being rebuilt. With the GPU process, EGL/Skia live in a dedicated process and
buffers are sent to the UI process for presentation; the BB10 backend already
provides the EGL display and SHM presentation path.

### J.22 GPU compositing working (final fix)

`AcceleratedSurface::SwapChain`'s switch over `PlatformDisplay::Type` had no
case for `Type::Default`, which is the QNX display type; `m_type` therefore
stayed `Type::Invalid` and no accelerated frames were produced. Patch
`0051-qnx-swapchain-shared-memory.patch` adds:

```
#if OS(QNX)
case PlatformDisplay::Type::Default:
    m_type = Type::SharedMemory;
    break;
#endif
```

Verified on the Classic with the DFG + JIT-default runtime:

```
DrawingArea: acceleratedCompositingEnabled=1
DrawingArea: LayerTreeHost renderer=...
SkiaGLContext: interface validate=1
SkiaGLContext: grContext=...
AcceleratedSurface::sendFrame
WPEViewBB10: render_buffer type=WPEBufferSHM shm=1
AcceleratedSurface::didRenderFrame target=1
viewInfo: renderCount=55 screenVisible=1 wpeMapped=1
```

The final GPU patch set is:

| Patch | Purpose |
|---|---|
| 0046 | DFG JIT enabled for 32-bit ARM |
| 0047 | null ArrayProfile in 32-bit by-val slow path (baseline JIT fix) |
| 0048 | JIT enabled by default on QNX ARM |
| 0049 | EGL default display on QNX (`PlatformDisplayDefault`) |
| 0050 | assembled GLES interface with eglGetProcAddress/dlsym resolver |
| 0051 | QNX swap-chain `SharedMemory` presentation |

`GRAPHICS_ROOT` and `ADRENO` must be set (the app launcher normally does
this); `run-engine-service.sh` sets them for `BB10_GPU=1`.

### J.23 Final clean build and GPU-mode patch set

A clean source tree (`wpewebkit-final`) was built with the full patch set in
`/cache/build/wpe-final`. For GPU mode, patches 0042 (compositing preference
off on QNX) and 0043 (WPE preferences force compositing off) must be reverted;
they exist for the CPU fallback. The GPU patch set is therefore:

`0001-0022, 0026-0041, 0044-0045, 0046-0051` (0042/0043 reverted)

`run-engine-service.sh` uses `BB10_GPU=1` to set `GRAPHICS_ROOT`, `ADRENO` and
to stop forcing `WEBKIT_SKIA_ENABLE_CPU_RENDERING`.

### J.24 GPU compositing completed

The final clean runtime (all debug logging removed, full patch set
`0046-0051`, 0042/0043 reverted) was built in `/cache/build/wpe-final`,
deployed to the Classic, and verified:

```
viewInfo: renderCount=64 screenVisible=1 wpeMapped=1 visibleFlag=1
state:    https://example.com/  "Example Domain"  progress=1.0
```

The Skia GPU context on the Adreno 225 composites accelerated layer trees,
and the resulting shared-memory frames are presented to the BB10 Screen
window by `WPEToplevelBB10`.

### J.25 Zero-copy on BB10: EGL_QNX_shared_image probe

The Adreno 225 exposes no `EGL_EXT_image_dma_buf_import` /
`EGL_MESA_image_dma_buf_export`, so Linux DMA-BUF transport cannot be used.
QNX provides `EGL_QNX_shared_image` instead:
`eglShareImageQNX(display, image, attrs) -> EGLSharedImageQNX` and
`EGL_SHARED_IMAGE_QNX (0x3170)` as an `eglCreateImageKHR` target.
`tools/bb10-share-probe.c` tests this.

In-process roundtrip (EGLImage from `EGL_GL_TEXTURE_2D_KHR` -> share ->
re-import -> texture -> readback): **PASS**, pixel `255,0,0,255`.

Cross-process (producer writes the handle to a file, consumer imports):
image creation reports success but the consumer reads `0,0,0,0` - **FAIL**.
The handle is not usable across two independently created EGL displays as-is;
it may require a shared Screen group/context or a Screen-buffer-backed image.
The probe is in the repo for further work.

Cross-process follow-up:
- Putting producer and consumer in the same Screen window group does not
  help: the consumer imports the handle (image non-null) but reads black.
- Wrapping a Screen render buffer as an EGLImage with target 0x3130 fails with
  EGL_BAD_PARAMETER (0x300c); that guessed target is wrong.
- libEGL's eglCreateImageKHR disassembly did not expose an obvious QNX native
  buffer target constant.

Conclusion so far: eglShareImageQNX works within one process
(EGLImage -> shared -> EGLImage), but the handle is not usable across two
independent processes as tested. True cross-process zero-copy on BB10 needs
either a Screen-buffer-backed image with the correct QNX target or a
different sharing mechanism; the Adreno 225 has no DMA-BUF import/export.

### J.26 Direct rendering (WebProcess owns the Screen window) - in progress

Platform primitive proven (`tools/bb10-direct-render.c`): a second process
joins the group, owns a GLES2 child window, renders and posts; the group owner
receives the child window handle via SCREEN_EVENT_CREATE.

WebKit integration so far:
- New `RenderTargetDirectBB10` in `AcceleratedSurface`: joins the group from
  `BB10_DIRECT_GROUP`, creates the Screen window, makes the compositor's EGL
  context current on the window surface, renders to FBO 0 and swaps.
- SwapChain selects `BB10Direct` when the env var is set.
- `bb10-engine` exports `BB10_DIRECT_GROUP` from the view's group.

Current state: with a group, `BB10 swap chain: ... type=3` (direct) is logged
and the WebProcess exits before `SwapChain::nextTarget` or the target
constructor run; the shared-memory path (no group) still renders
(renderCount 65). The crash is in the direct-mode startup path and still needs
to be located (core dump exists in /var/log/WPEWebProcess.core).

Follow-up after adding nextTarget logging: in direct mode,
`SwapChain::nextTarget()` is never reached - the WebProcess exits right after
the SwapChain constructor logs `type=3`. The shared-memory path (no group)
still works (`renderCount=65`). A fresh core is at
`/var/log/WPEWebProcess.core`; the crash thread's registers were extracted
(pc=0x010b4668, lr=0x010a17b8) but the QNX link-map note could not yet be
decoded to attribute the PC to a module. Next step is to symbolize that PC
(or add logging around the compositor startup immediately after the SwapChain
constructor).

Direct-render debugging note: the core register dump does not match the live
process address layout (live libWPEWebKit segments sit at 0x7c... while the
core's PC is 0x010b...), so core-based symbolization is unreliable. The
remaining investigation has to be trace-based: log the compositor startup
between the SwapChain constructor and SkiaGLContext creation, since the
WebProcess exits in that window when BB10Direct is selected. The shared-memory
path in the same runtime is healthy.

Safety fix: direct rendering is now opt-in (`BB10_USE_DIRECT=1` in the engine
environment). Without it the engine does not export `BB10_DIRECT_GROUP`, and
normal browsing uses the working shared-memory GPU compositing path. The
experimental direct-render code remains in the tree for further debugging.

### J.27 Direct rendering verified (WebProcess owns the Screen window)

With `BB10_USE_DIRECT=1` the WebProcess now renders accelerated frames straight
into a visible GLES2 Screen window in the shell group - no shared-memory
transport, no copy into a UI-process buffer:

```
BB10 swap chain: group=bbtestgroup type=3
BB10 nextTarget: type=3 free=0 locked=0
BB10 direct: window created group='bbtestgroup' size=720x720 visible=1
BB10 direct: context config id=6 found=1
BB10 direct: surface=4 err=0x3000
AcceleratedSurface::didRenderFrame target=1
AcceleratedSurface::sendFrame
state: https://example.com/ "Example Domain" progress=1.0
```

Two bugs fixed on the way:
- `AcceleratedSurface::shouldPaintMirrored()` hit `RELEASE_ASSERT_NOT_REACHED()`
  for the new swap-chain type; it now returns false for `BB10Direct`.
- `eglMakeCurrent` failed with `EGL_BAD_MATCH` until the window surface was
  created with the compositor context's own `EGL_CONFIG_ID`.

The direct path uses a single Screen window with its own double buffering.
Remaining coordination work: the UI process still keeps its own page window
(should be hidden in direct mode) and geometry/z-order/input are not yet
forwarded between the two processes.

### J.28 Direct rendering as the default

- Direct mode is now selected whenever the view has a Screen group
  (`BB10_DIRECT_GROUP`); `BB10_NO_DIRECT=1` opts out. The previous
  `BB10_USE_DIRECT` opt-in is gone.
- The WebProcess-owned window sits at z-order 2 (above the UI process page
  window) and is `SCREEN_SENSITIVITY_NEVER`, so touch/trackpad input keeps
  flowing to the UI process window and into the page through the normal
  WebKit path.
- Geometry and visibility are forwarded from the engine to the WebProcess
  through `$TMPDIR/bb10-direct-geometry-<group>.txt`; a 250 ms GSource in
  `RenderTargetDirectBB10` applies position/size/visible to the Screen window.
- One Screen window per view is used (the swap chain reuses a single locked
  target in direct mode).

### J.29 Geometry forwarding verified

With the direct path as the default, `setGeometry(0, 0, 720, 600)` from the
shell API is applied to the WebProcess-owned Screen window:

```
BB10 direct: window created group='bbtestgroup' size=720x720 visible=1
BB10 direct: geometry 0,0 720x600 visible=1
```

The direct-render integration is complete: the WebProcess owns the visible
Screen window in the group, renders accelerated frames with the Adreno 225 and
swaps them directly, geometry/visibility follow the shell, input remains on the
UI process window, and `BB10_NO_DIRECT=1` opts out.

### J.30 Touch sessions: focus cannot be taken by the engine window

The shell's `createTouchInputSession`/`destroyTouchInputSession` calls now
attempt to move Screen input focus to/from the page window. On the Classic:

```
bb10-engine: touch session focus rc=-1 readback=0
```

`screen_set_window_*_property_iv(SCREEN_PROPERTY_FOCUS)` is refused for the
engine's child window, and an injected swipe still produces no events in the
engine's Screen input thread. Input focus belongs to the app/shell window that
owns the group; a separate engine process cannot claim it for its child
window.

Consequence: touch input, the virtual keyboard and the shell's window
animations all need cooperation from the app process (event forwarding or a
shared Screen session). The engine-side implementation alone cannot complete
this part of platform integration.

### J.31 Touch focus is owned by the navigator

The platform-owner proof (`tools/bb10-platform-owner.c`) creates its own
application window, window group and Screen touch session, and forwards touch
packets to the engine's UDP input port. Even for the group-parent application
window:

```
owner: focus rc=-1 readback=0
```

`SCREEN_PROPERTY_FOCUS` cannot be set by the app; input focus is assigned by
the BB10 navigator when an app is brought to the foreground. SSH-launched
processes have no navigator focus, so injected touches are not delivered to
them. Real touch delivery therefore requires the owner code to run inside an
installed, foregrounded app - which is the "our own app owns the platform"
model - not a standalone SSH process.

### J.32 Memory tuning

Measured on the Classic after loading three pages (engine, WebProcess,
NetworkProcess, `pidin pmem` private columns):

```
before: engine 27M, network 23M, web 124M
after (back/forward page cache disabled): engine 26M, network 20M, web 107M
```

The page cache keeps whole documents alive; disabling it saves about 20 MB in
total on a 2 GB device. The setting is in `bb10-engine` (`enable-page-cache`
false). Further candidates: trimming the 30 MB ICU data file and capping the
JSC heap.

ICU trimming experiment: `icupkg -r` with a list of non-en/root locale
resources produced a 16.5 MB package (from 31.9 MB), but the WebProcess
crashed at startup with it. The full data file was restored and the page
loaded normally again, so the trim was reverted for stability. The package is
kept at `engine/build/icudt76l-trim.dat` for a future, dependency-checked
trim (ICU reports missing-item dependencies; only remove items after a clean
`icupkg` run and a full page/Intl test pass).

Correction to J.32: a controlled back-to-back measurement (same three
navigations, one view) shows the same WebProcess data size with the page cache
on and off (107 MB both). The earlier 124 -> 107 MB figure was not controlled
and should not be attributed to the page-cache setting. The page cache is a
UX tradeoff (instant Back/Forward with preserved state), not a proven memory
win. The engine now keeps WebKit's stock default (page cache on), with
`BB10_PAGE_CACHE=0` and the runtime `setPageCacheEnabled` method as opt-outs.
