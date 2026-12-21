# QNX/BB10 JIT patches for WPE WebKit 2.54.4

These are the first patches for the engine's G0 gate. They are deliberately small and
platform-only; they do not change WebKit behaviour on other ports.

The reference is `../../WebKit-BB10` (BlackBerry's 2013 WebKit 537.35 tree,
`BB10_2_1`). It is WebKit1/GCC 4.6, so nothing applies directly, but it is the only public
QNX WebKit port that enabled JSC's JIT and it contains the QNX primitives we need.

## The critical build flag: `-mthumb`

`bb10-cxx20` targets ARMv7 but defaults to **ARM mode**. Check:

```sh
bb10-clang++ -dM -E -x c++ /dev/null | grep -E '__thumb|__ARM_ARCH_ISA'
# __ARM_ARCH_ISA_ARM 1, no __thumb2__ -> WTF_CPU_ARM_THUMB2 = 0
```

Modern JavaScriptCore has no traditional-ARM assembler (`ARMAssembler.h` is gone in 2.54);
the only ARM JIT is `ARMv7Assembler.h`, guarded by `ENABLE(ASSEMBLER) && CPU(ARM_THUMB2)`.
So `-mthumb` is **required**, not optional:

```sh
-mthumb   # makes __thumb2__ defined; PlatformCPU.h sets WTF_CPU_ARM_THUMB2=1
```

The stock tree used `-mthumb -mthumb-interwork` for PlayBook
(`Source/cmake/OptionsBlackBerry.cmake` lines 128-131). Clang accepts `-mthumb`; the
interwork flag is not needed for an all-Thumb build.

## What the reference gives us

| Need | WebKit-BB10 reference | 2.54.4 today | Patch |
|---|---|---|---|
| JIT/DFG/LLInt defaults | `Source/cmake/OptionsBlackBerry.cmake`: `ENABLE_JIT ON` for non-x86, `ENABLE_DFG_JIT ON`, `ENABLE_LLINT ON` | QNX falls into the `else()` branch: JIT off, C loop, system malloc | `0001-qnx-arm-jit-defaults.patch` |
| Capstone disassembler | not needed | JSCOnly forces it on for ARM, but the release tarball omits `ThirdParty/capstone` | `0004-qnx-no-capstone.patch` |
| Thumb2 codegen | `-mthumb -mthumb-interwork` | toolchain defaults to ARM mode | build flag `-mthumb` |
| I-cache flush | `Source/JavaScriptCore/assembler/ARMAssembler.h`: `msync(code, size, MS_INVALIDATE_ICACHE)` | `ARMv7Assembler.h` has only Darwin/Linux and `#error` otherwise | `0002-qnx-arm-cacheflush.patch` |
| FPSCR denormals | `Source/WTF/wtf/ThreadingPthreads.cpp`: `enableIEEE754Denormal()` | absent | `0003-qnx-thread-fpscr.patch` |
| Executable memory | `Source/WTF/wtf/OSAllocatorPosix.cpp`: QNX `MAP_LAZY`/`MAP_FIXED` plus `mmap(PROT_EXEC)` | `OSAllocatorPOSIX.cpp` has QNX only in `commit()`; JIT pool is mapped W+X | test first; port the reserve/decommit branches if the pool misbehaves |
| Hardware integer divide | `MacroAssemblerARMv7.cpp`: `SYSPAGE_ENTRY(cpuinfo)->flags & ARM_CPU_FLAG_IDIV` | removed; falls back to software | optional performance patch |
| Stack scanning for GC | `MachineStackMarker.cpp`: `/proc/self/as` + `devctl(DCMD_PROC_TIDSTATUS)` | modern uses WTF thread stack metadata; `StackBounds.cpp` still read `tls->__stacksize` | `0005-qnx-stackbounds.patch` |
| `MemoryFootprint` | not in old tree | generic file calls `memoryStatus()` that QNX does not define | `0006-qnx-memoryfootprint.patch` |
| LLInt `globaladdr` | old LLInt did not use this form | offlineasm only emitted the ELF GOT path for Linux | `0007-qnx-globaladdr.patch` |
| `mcontext_t` register access | old `MachineStackMarker` used `/proc` | QNX branch only had x86_64/ARM64 | `0008-qnx-arm-machinecontext.patch` |
| Memory pressure | not in old tree | generic file lacks `holdOffTimerFired()` | `0009-qnx-memorypressure-holdoff.patch` |
| ICU static link order | n/a | `data` was before `uc`/`i18n`; static ICU needs data last | `0010-qnx-icu-link-order.patch` |
| 32-bit JIT policy | `Platform.h` enabled JIT on ARM | modern `PlatformEnable.h` forces JIT/DFG off for `JSVALUE32_64` | `0011-qnx-enable-arm-jit.patch` |
| Regex JIT | ChangeLog: "JIT is working... YARR_JIT is crashing at this time though, so disable it" | enabled with JIT | test; run `jsc --useRegExpJIT=false` to isolate |

## Apply

From the extracted WPE 2.54.4 tree:

```sh
patch -p1 < engine/patches/0001-qnx-arm-jit-defaults.patch
patch -p1 < engine/patches/0002-qnx-arm-cacheflush.patch
patch -p1 < engine/patches/0003-qnx-thread-fpscr.patch
patch -p1 < engine/patches/0004-qnx-no-capstone.patch
patch -p1 < engine/patches/0005-qnx-stackbounds.patch
patch -p1 < engine/patches/0006-qnx-memoryfootprint.patch
patch -p1 < engine/patches/0007-qnx-globaladdr.patch
patch -p1 < engine/patches/0008-qnx-arm-machinecontext.patch
patch -p1 < engine/patches/0009-qnx-memorypressure-holdoff.patch
patch -p1 < engine/patches/0010-qnx-icu-link-order.patch
patch -p1 < engine/patches/0011-qnx-enable-arm-jit.patch
```

## Build flags

The patches set the QNX defaults, but keep these explicit in the build script so a plain
tree cannot silently fall back to the C loop:

```sh
-DENABLE_JIT=ON
-DENABLE_DFG_JIT=ON
-DENABLE_FTL_JIT=OFF
-DENABLE_C_LOOP=OFF
-DENABLE_WEBASSEMBLY=OFF        # FTL is 64-bit only; revisit later
-DENABLE_SAMPLING_PROFILER=OFF  # enable after JIT is stable
-DUSE_SYSTEM_MALLOC=ON          # mimalloc is a separate experiment
-DCMAKE_C_FLAGS="-mthumb ..."
-DCMAKE_CXX_FLAGS="-mthumb ..."
```

Do **not** enable mimalloc by default yet. The old BB10 port used the system allocator;
2.54's `USE_MIMALLOC` option exists, but it must be tested on QNX/ARMv7 separately. If it
works, add QNX to the ARM branch later.

## If G0 fails

- **Build dies in `ARMv7Assembler.h`**: `-mthumb` missing or `0002` not applied.
- **JIT maps but crashes on first execution**: check `/proc/<pid>/maps` for `rwx`
  anonymous pages, then verify the `msync(MS_INVALIDATE_ICACHE)` path ran.
- **Floating-point tests fail / denormals flush to zero**: `0003` not applied.
- **Crash in regex**: rerun with `--useRegExpJIT=false`; if that fixes it, disable
  regex JIT for the first engine build (the old port did the same).
- **Crash in GC**: the modern stack marker may need the QNX `/proc/self/as` fallback.
