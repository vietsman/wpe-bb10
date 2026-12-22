# Direct rendering on BB10 - options

Goal: show WebKit-rendered page frames on the panel with **no extra
copies whatsoever** ("direct rendering" = the WebProcess presents its own content).

## Measured constraints (all verified on device in this project)

1. A Screen window is a process-local handle. The app and the WebProcess
   cannot render into one window.
2. Cross-process GPU buffer sharing is unavailable: `eglShareImageQNX`
   handles do not cross processes; there is no DMA-BUF in this stack.
3. The Adreno EGL driver does not present a WebProcess-owned Screen window:
   `eglSwapBuffers` and `eglPostSubBufferNV` return success but the panel
   never updates. Posting that EGL buffer with `screen_post_window` corrupts
   the driver heap (SIGABRT in QNX malloc).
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
- Cons: same copy count as B; the UI must be told not to display garbage.
- Status: not built; B is the working variant of this idea.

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

Pursue **A** (the user's direction; the only zero-copy path), with **D** as a
cheap parallel probe, and keep **B** as the currently working fallback.
