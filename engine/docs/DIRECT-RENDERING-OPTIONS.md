# Direct rendering on BB10 - options

> **Update 2026-12-24: criterion 3 PASS.** Direct presentation works with a
> WebProcess-owned Screen child window in the app's group: the WebProcess
> draws the FBO texture as a full-screen quad on an EGL window surface (Skia
> context/config), calls `eglSwapBuffers` + `screen_post_window` (rc=0 in
> foreground), and the UI process skips the SHM copy/post. No `glReadPixels`
> and no CPU copy on the frame path; user visually confirmed the foreground
> alternating-color page and a 5-minute soak passed (+444 `post rc=0` frames,
> 0 fatal, 0 bitmap/UI-copy lines). This is a variant of Option C built on the
> existing SHM frame loop for IPC flow control. Details:
> `engine/direct-rendering/README.md` and `PROGRESS.md`.
> The earlier "posting that EGL buffer corrupts the driver heap / never
> presents" result was caused by driver-trap combinations (notably a VBO made
> with `glBufferData` on the Skia context, which crashes `eglDestroyContext`,
> and a mismatched EGL config/context); see PROGRESS.md for the stage bisect.
>
Goal: show WebKit-rendered page frames on the panel with **no extra
copies whatsoever** ("direct rendering" = the WebProcess presents its own content).

## Measured constraints (all verified on device in this project)

1. A Screen window is a process-local handle. The app and the WebProcess
   cannot render into one window.
2. Cross-process GPU buffer sharing is unavailable: `eglShareImageQNX`
   handles do not cross processes; there is no DMA-BUF in this stack.
3. The Adreno EGL driver does not present a WebProcess-owned Screen window
   with `eglSwapBuffers` alone; the working sequence is `eglSwapBuffers` +
   `screen_post_window` on the EGL buffer in foreground (post returns `EBUSY`
   when background/locked). Earlier heap-corruption/SIGABRT results were
   traced to a VBO created via `glBufferData` on the Skia context and to
   config/context mismatch, both fixed in the final build.
4. The compositor's frame loop needs the UI-process round trip
   (`AcceleratedSurface::FrameDone` / `wpe_view_buffer_released`); without
   it exactly one (unpainted) frame is produced.
5. `glReadPixels` supports RGBA only (BGRA returns black) and must run in
   `sendFrame`, after the frame is drawn.
6. `WebKit::WebProcessMain` is exported from libWPEWebKit - the
   WPEWebProcess executable is a thin entry, which makes in-process
   experiments cheap to build.

## Option A - In-process WebProcess (single process)

Run `WebProcessMain` on a thread of the UI process (`BB10_INPROCESS_WEB`).
Then the renderer lives in the app process, where the EGL surface is the
app's own Screen window - the stock WebKit1 layout - and zero-copy is
possible.

- Status: prototype built (`engine/inprocess/`), the UI process deadlocks
  (main thread REPLY to io-pkt, another thread on a condvar).
- Pros: the only design that can reach zero copies; matches the user's
  direction.
- Cons: process-wide role flags (`isInWebProcess()`), a shared RunLoop
  singleton, double `InitializeWebKit2()`, signal handlers, JSC VM setup.
- Next step: instrument each init stage to find the deadlocked wait.

## Option B - Hybrid (keep the SHM flow, also post a WebProcess window)

The shared-memory flow stays exactly as now (it drives the loop), and the
WebProcess additionally posts the readback into its own Screen window.

- Status: built; the WebProcess window posts continuously and displays when
  in the foreground group.
- Pros: robust, keeps the working architecture.
- Cons: keeps the copy and adds a second window - no performance win.

## Option C - Direct target with the SHM round trip retained

The direct target renders into its Screen window, but still sends the frame
message (with the untouched buffer) so the UI process releases it and the
loop continues; the UI post is suppressed (`BB10_NO_POST`).

- Pros: one process does the display, loop is driven by the existing protocol.
- Status: **implemented and verified (criterion 3 PASS, 2026-12-24)**. The
  WebProcess renders into an FBO texture and draws it on its own Screen child
  window with an EGL quad post; the UI process skips the SHM copy/post while
  the frame-done / buffer-release IPC loop still runs. No `glReadPixels`, no
  CPU copy. The presenter is per-view with geometry/visibility/z-order/group
  forwarded from the UI toplevel over IPC (`SetQuadState`), resizes its EGL
  surface, and cleans up on compositor teardown. See
  `engine/direct-rendering/README.md`.

## Option D - Driver research: make eglSwapBuffers present

Investigate why a WebProcess-owned window is not presented while an
app-owned one is: QNX Screen window class/permissions, EGL config or
platform attributes, or a Screen compositor restriction on foreign window
groups. If a window property unlocks presentation, direct rendering works
with no WebKit changes.

- Pros: cheapest if it works; keeps WebKit2 intact.
- Cons: unknown cause; no public documentation found so far; could be a
  hard platform restriction.

## Recommendation

Criterion 3 is satisfied by the built **Option C variant** (WebProcess-owned
EGL quad + `screen_post_window`, SHM IPC loop retained, UI copy suppressed).
Remaining engine work is per-view generalization, presenter lifecycle cleanup,
removing diagnostics, and scroll/high-FPS/resolution validation; see
`engine/direct-rendering/README.md`. The in-process Option A work is archived
in `engine/inprocess/` and is not used.
