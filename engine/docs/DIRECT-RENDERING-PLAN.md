# Direct rendering on BB10 - research and solution plan

Goal: get page content onto the panel without the extra copies of the
two-process design, ideally with the WebProcess presenting its own window.

## Research findings

### Stock BB10 WebKit (work/WebKit-BB10)
- The stock browser rendered inside the **app process** (WebKit1 layout).
  Its EGL surface was the app's own Screen window, and plain
  `eglSwapBuffers` presented it (EGLSurface.cpp line 99). No `screen_post_window`
  and no frame handshake exist in the port.
- Window creation is not in the open WebKit sources - it lived in the closed
  `libwebview`/`weblauncher`. The repo only handles touch events
  (WebPage.cpp). So the exact window properties of the stock browser cannot
  be read from source; the pulled stock libraries are the only reference.

### Current WPE WebKit 2.54.4 (our tree)
- WebKit2 splits UI process and WebProcess. The compositor's frame loop is
  buffer-driven: after a frame the WebProcess waits for the buffer release /
  `FrameDone` sent by the UI process (`ThreadedCompositor`,
  `AcceleratedBackingStore::frame()`, `WPEViewBB10`).
- Presentation of a WebProcess-owned Screen window does not work on the
  Adreno driver: `eglSwapBuffers`/`eglPostSubBufferNV` are no-ops, and posting
  the EGL-owned buffer from the WebProcess corrupts its heap (SIGABRT in QNX
  malloc).
- `glReadPixels` supports RGBA only (BGRA returns black) and the FBO is empty
  at `didRenderFrame` time - the readback must happen in `sendFrame`.
- Cross-process GPU buffers do not exist here: `eglShareImageQNX` handles do
  not cross processes, and there is no DMA-BUF.

### Platform limits (independent of our code)
1. A Screen window is a process-local handle - two processes cannot share it.
2. There is no cross-process GPU buffer sharing on this driver.
3. The Adreno EGL driver does not present a window owned by a non-app process.

## Solution paths

### A. Single-process merge (in-process WebProcess) - stock-like
Run the WebProcess inside the UI process, so rendering happens in the app
process where the EGL surface is the app's window.
- Evidence: `WebKit::WebProcessMain` is already exported from libWPEWebKit;
  a prototype launcher patch exists (`engine/inprocess/`, `BB10_INPROCESS_WEB`).
- Status: the prototype starts the WebProcess on a thread but the UI process
  deadlocks (main thread in REPLY to io-pkt, another thread on a condvar).
- Payoff: the only path to zero-copy presentation.
- Effort: high. Risk: high (process-wide role flags, one run loop, double
  `InitializeWebKit2`).
- Next steps: instrument the init stages of `WebProcessMain`, resolve the
  role-flag conflicts one by one, then re-test presentation.

### B. Two-process, UI-process presentation (current, shipping)
The WebProcess renders into an FBO; the UI process copies and posts.
- Status: works - whatismybrowser.com and reddit.com captured on the panel.
- Variants to measure:
  - B1: GPU compose + readback (current default).
  - B2: CPU raster into the shared bitmap (no GPU readback) - compare speed.
  - B3: damage-aware partial readback - read only the damaged rectangle.
- Payoff: correctness now; the copy stays.

### C. ForeignWindowControl integration (Cascades app owns the window)
The app (UI track) creates a `ForeignWindowControl`; the engine's UI process
renders into that window. This is the app-owns-the-window model inside two
processes, and it is how a native BB10 app normally embeds foreign content.
- Evidence: bb10-pitfalls "ForeignWindowControl and Screen windows" - a child
  window adopted with `SCREEN_PROPERTY_ID_STRING` + `screen_join_window_group`,
  z-order trade-offs, `SCREEN_SENSITIVITY_NO_FOCUS` for keyboard ownership.
- Payoff: the app controls presentation and input; the WebProcess copy stays.
- Effort: medium; depends on the UI app.

### D. GPU-process architecture (ENABLE_GPU_PROCESS=ON)
Move GL to the GPU process. It is still a non-app process, so presentation
would hit the same driver limit; only the copy location moves.
- Payoff: low for this problem.

### E. Driver/window-class research
Discover what makes a navigator window presentable (window class, group
hierarchy) and try to give that to the engine's window.
- Evidence: none yet; the relevant code is closed source.
- Payoff: uncertain; could make direct rendering work in the current design.

## Recommended order
1. Keep B shipping (it is the only configuration with verified output).
2. Pursue A (the only zero-copy route): diagnose the deadlock, then resolve
   role conflicts. Each step is testable with `BB10_INPROCESS_WEB=1`.
3. In parallel, measure B2/B3 (cheap, could improve the shipping path).
4. C is the app track's integration; D and E are low-priority research.
