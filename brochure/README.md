# Brochure

A lightweight BlackBerry 10 browser. The UI is HTML/CSS/JS rendered by WPE
WebKit, the same way the stock browser's chrome works; the page you browse is
a second WPE view. The engine runs as a child process of the app in
shared-memory presentation mode.

```
+--------------------------- Brochure app process ---------------------------+
| native shell (shell.c)                                                     |
|   Screen application window + window group "brochure" (full panel size)    |
|   starts/supervises the engine child process                               |
|   stages engine/libs/ICU/bundle/GIO module into /dev/shmem (RAM)           |
|   virtual keyboard: engine asks over UDP 8767, keys forwarded to UDP 8766  |
|                                                                            |
|   bb10-engine (child)                                                      |
|     chrome view  - assets/chrome/index.html, full screen, z=1             |
|     page views   - created by the chrome through the HTTP API, z=2         |
|     HTTP API 127.0.0.1:8785, UDP input 127.0.0.1:8786                      |
+----------------------------------------------------------------------------+
```

The chrome page is loaded with the engine as its document base URI, so its
`fetch('/call')` is same-origin. It creates page views, sizes them between the
bars, navigates them and polls `getState` for the address bar, progress and
button states.  The native shell queries the display size and physical size
and passes the device's real `w/h` and `du` (px per design unit) to the chrome;
all chrome CSS sizes are in `rem` where `1rem = 1du`.

## Layout

- `native/shell.c` - native shell: platform ownership, dynamic display size
  and design-unit (du) detection, RAM runtime staging, engine supervision,
  single-instance takeover, virtual-keyboard plumbing.
- `assets/chrome/index.html` - the whole browser UI in one file (markup, CSS,
  JS). It is an original clean-room reconstruction of the stock browser's
  chrome; no stock browser code is used. Sizes are in BlackBerry 10 design
  units (`1rem = 1du`, set from the display's px-per-du: 8 Classic, 9 Q10,
  10 Z10, 12 Passport, 6 at 540x960) so the layout scales across BB10 phones.
  The start grid uses CSS grid (`minmax(24rem, 1fr)`, square tiles) - three
  columns on 720/768 px phones, four on the Passport; panels are capped with
  viewport widths and all text/icons/spacing scale with du.
- `stage-engine.sh` - stages the runtime and builds `bb10-engine` from a
  snapshot of `engine-service.cpp` (uses `WPE_RUNTIME`, default
  `runtime/wpe`).
- `runtime/wpe/`, `runtime/wpe-current/` - verified WPE runtime snapshots.
- `build.sh` - stages the engine runtime and packages `build/Brochure.bar`
  (bumps the build id).
- `scripts/deploy.sh [host]` - SIGTERMs this package's processes and installs
  `build/Brochure.bar` via the installer PPS job.

## Chrome

The single-file chrome implements: bottom 10 du action bar (tabs, Back,
address field with secure-certificate mark, Stop/Clear, overflow menu); a
3.75 du mini-bar after 3 s on a loaded page; address/search edit overlay
with quoted query, provider dropdown and normalized suggestion row; right
overflow menu (Reload, Forward, Settings); tabs panel (up to two page tabs,
the engine allows three views including chrome); Settings screen with search
provider selection; start-page tile grid; toasts and load progress.

## Build

```sh
WPE_RUNTIME="$PWD/runtime/wpe-current" ./build.sh
```

Requires the `yamsergey/bb10-ndk:0.6` image (BB10 NDK 10.3.1) and the
`bb10-wpe-build` container for the engine compile.

## RAM staging (0.1.0.118+, current 0.1.0.129)

On launch the shell stages the WPE runtime as a **flat** set of files in the
RAM-backed `/dev/shmem/var` directory (and `/dev/shmem/var/tmp` for the GIO
module): `libWPEWebKit-2.0.so.1` under its SONAME, the glib/gio/gobject/
soup/nghttp2/psl libraries, the engine and `WPEWebProcess`/`WPENetworkProcess`,
injected bundle, ICU data, CA bundle and GIO module.  Fonts, graphics drivers
and small caches stay on their packaged paths for this first pass; this is a
temporary crash mitigation, not a complete fix, and no engine code was
changed for it.  QNX
`/dev/shmem` lets the app uid create/overwrite regular files in existing
directories but refuses `mkdir(2)` there, so no subdirectories are needed.  The engine is started with
`LD_LIBRARY_PATH=/dev/shmem/var:...`, `GIO_EXTRA_MODULES=/dev/shmem/var/tmp`,
`WEBKIT_EXEC_PATH=/dev/shmem/var`, `WEBKIT_INJECTED_BUNDLE_PATH=/dev/shmem/var`,
`ICU_DATA=/dev/shmem/var`, `FONTCONFIG_FILE` in the app data dir and
`SSL_CERT_FILE=/dev/shmem/var/ca-certificates.crt`.  `/tmp` on this OS
image is a root-owned eMMC directory not writable by the app uid.
The staging copy is done in-process (fopen/fread/fwrite, no `/bin/sh`)
because the app sandbox cannot rely on shell/rm/cp.  Existing staged files
have their owner-write bit restored before overwrite (devc-shmem reports
copied files as read-only after the first write).  A staged engine that
fails to become healthy falls back to the packaged eMMC runtime.
`STAGE_ID` lets relaunches reuse an already staged tree; the staged engine is
health-checked and a failed stage falls back to packaged eMMC paths.  Motive: the
repeated kernel resets (all the same `vm_pageio@301` assertion in
`procnto`, `Reset Cause 0x100 kernel`, active aspace `devb-sdmmc-rim-msmsdcc`)
happened while the app paged its runtime/caches from eMMC; see
`build/forensics-2310/` and `../engine/docs/INCIDENT-2026-12-13.md`,
`INCIDENT-2026-12-14.md`, `OPTIMIZATION.md`. RAM staging alone did not
prevent the reset in the engine project's Browser2026 either; it is the
first mitigation, not a proven fix.

## Single-instance and launch handling

A launch while an instance is alive takes over: the new process SIGTERMs the
old Brochure shell (verified via `/proc/<pid>/cmdline`), waits for its engine
to exit, acquires `brochure.lock` and starts fresh.  SIGTERM only, never
`kill -9` mid-load.

## Reset investigation

The kernel reset is the same QNX `vm_pageio@301` assertion across resets:
valid object state 4/5, actual 2/0x16, deliberate `udf #0xfffd` panic; not
OOM ( >1.18 GB free at crash time).  Preserved ring buffers are in
`build/forensics-2310/`.  On blackberry-976e, loading tiny pages
(example.com, `/tmp/brochure-www/t1.html`) is safe; loading the stripped
local Wikipedia (`wiki_plain.html`, 363 KB) reproduced the reset, matching
remote Wikipedia in the app.  Heavy-page tests remain restricted to a single
controlled run after safe staging verification.
