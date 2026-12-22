# Direct rendering on BB10 - research and solution plan

Goal: show page content from the WPE WebProcess on the Screen panel without
losing frames. "Direct rendering" means the WebProcess owns a Screen window
and presents frames itself.

## Platform facts (each verified on a Classic)

| Fact | Evidence |
|---|---|
| A Screen window is a process-local handle | windows belong to the Screen context that created them; no API to open another process's window |
| Cross-process GPU buffer sharing is unavailable | cross-process `eglShareImageQNX` handles are unusable; no DMA-BUF in this stack |
| The Adreno EGL driver does not present a WebProcess-owned window | `eglSwapBuffers`/`eglPostSubBufferNV` return success, panel never updates, in every `BB10_PRESENT` mode |
| Posting an EGL-owned buffer from the WebProcess corrupts the driver heap | SIGABRT "free malloc object that is not allocated" right after `screen_post_window` on that buffer |
| The compositor needs the UI round trip | `NonCompositedFrameRenderer` waits for `frameComplete()`, driven by the UI's `FrameDone`; direct mode produces exactly one (unpainted) frame |
| `glReadPixels` supports RGBA only | BGRA readback returns black on this driver |
| Screen pixmaps cannot carry this design | `screen_create_pixmap_buffer` fails EINVAL for every format/usage combination; pixmaps are context-local |
| The stock BB10 browser presented fine | it rendered in the app process (WebKit1), where the EGL surface is the app's own window |

## Solutions

### A. Pixmap handoff (WebProcess draws into a pixmap, UI posts it) - REJECTED
WebProcess creates a Screen pixmap, renders into it with EGL, UI process posts
its buffer. Dead because pixmap buffers cannot be created on BB10 and pixmaps
are not visible across processes.

### B. Single process (WebProcess inside the UI/app process) - IN PROGRESS
Merge the WebProcess into the UI process so the EGL surface is an app window.
Prototype (`BB10_INPROCESS_WEB`, `engine/inprocess/`): the WebProcess entry is
exported by libWPEWebKit, so the launcher runs it on a thread with the IPC
socket. First run deadlocks the UI process (main thread waiting on io-pkt,
another thread on a condvar). Needs the process-role conflicts resolved
(role flags, run loop, `InitializeWebKit2`). Largest effort, only route to
true zero-copy.

### C. Shared memory + UI-process presentation - WORKING (shipped default)
WebProcess renders into an FBO, reads it back (`glReadPixels`, RGBA), swizzles
into the BGRA `ShareableBitmap`, sends it over IPC; the UI process copies it
into the Screen window and posts, then replies `FrameDone`.
Cost: one CPU copy per frame. Verified: reddit.com and whatismybrowser.com
captured on the panel (`docs/evidence/`).

### D. GPU blit in the UI process - OPTIMIZATION (not yet built)
Keep C's flow but upload the shared bitmap as a texture in the UI process and
blit on the GPU into the window buffer instead of `memcpy`. Removes the CPU
copy cost, keeps the readback. Needs the UI process to own an EGL context
(already possible; the direct target created one there) and a Screen buffer
usable as an EGL destination.

### E. Direct EGL window - REJECTED
WebProcess owns the window and swaps. Does not present on this driver, and the
frame loop stops after one frame.

## Recommendation

1. Ship C (current default) - it is the only fully verified design.
2. Pursue D next: it is low risk and reduces the per-frame cost without
   touching the frame flow.
3. Keep B as the long-term project for zero-copy; the prototype and its
   deadlock are recorded in `engine/inprocess/`.
