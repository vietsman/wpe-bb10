# PROGRESS

## Goal
Port WPE WebKit 2.54 to BB10 (QNX) with direct GPU rendering, verified on device:
1. builds and starts on device
2. a real web page visible
3. GPU accelerated, no software rasterizer, no CPU readback/copy of frames
4. scrolling/animation for 5 minutes without a crash

## Current milestone
Criterion 3 - zero-copy presentation.

## What works
- WPE 2.54.4 builds for BB10 (bb10-wpe-build container, native arm64 on this Mac)
  and the engine starts on the phone.
- Real pages are visible on the Classic panel via the shared-memory path
  (reddit.com and whatismybrowser.com, captures in
  engine/docs/evidence/).
- JIT + DFG enabled; Skia GPU compositing works (GL context, GrDirectContext
  created; the render FBO contains the page pixels - verified by probe).
- The engine renders into an FBO; the UI process copies the readback into a
  Screen window and posts it.

## What fails and why
- Direct target (WebProcess owns the Screen window): only one (unpainted)
  frame is ever produced, in every presentation mode (swap, post-sub-buffer,
  readback+post). The WPE compositor's frame flow expects the UI-process
  buffer-release round trip that a self-presenting WebProcess does not make.
- eglSwapBuffers/eglPostSubBufferNV do not present a WebProcess-owned Screen
  window on the Adreno driver; posting the EGL-owned buffer corrupts the
  driver heap.
- Cross-process buffer sharing is unavailable (eglShareImageQNX handles do
  not cross processes; no DMA-BUF).
- In-process WebProcess (the only architecture that could reach zero-copy):
  launches, initializes on the main thread with a nested run loop, and after
  ~15 fixed defects still aborts under sustained operation. WebKit's roles
  assume sole ownership of process-wide state and the main run loop.

## Build / deploy commands
- Build (native, fast): `docker exec bb10-wpe-build sh -c 'cd /cache/build/wpe-dfg && ninja -j4 WebKit WebProcess'`
- Deploy one lib: `cat <lib> | ssh <phone> 'cat > /accounts/1000/shared/misc/bb10-wpe/lib/libWPEWebKit-2.0.so.1.deploy'` then `mv` to `.so.1.11.7` + pathtrust (the other names are symlinks).
- Start engine: ssh to the phone, run `/tmp/bb10-engine` with the full env (see engine/fallback/start-engine.sh).
- Assert-enabled diagnostics: `/cache/build/wpe-assert`.

## Latest results (2026-12-23)
- EGL probe on device: extensions include EGL_KHR_image_pixmap, EGL_KHR_image,
  EGL_KHR_gl_renderbuffer_image, EGL_NV_post_sub_buffer, EGL_QNX_shared_image;
  GL_RENDERER=Adreno (TM) 225.
- Tried EGLImage from the Screen window buffer as the FBO color buffer:
  eglCreateImageKHR returns no image with no EGL error - the pixmap path is
  not functional on this driver.
- Isolated minimal test (tools/bb10-egltest.c, variants):
  - EGL window surface needs Screen buffers first (else EGL_BAD_ALLOC).
  - eglSwapBuffers succeeds but the panel does not update.
  - Posting the window buffer after swap does not help.
  - An initial screen_post_window before EGL makes eglCreateWindowSurface
    fail (EGL_BAD_ALLOC) - EGL and Screen posting cannot share one window.
- Conclusion: on this driver, EGL rendering and Screen presentation cannot
  share a window; frames must be read back and posted by the process that owns
  the window. The shared-memory design (WebProcess renders FBO, UI process
  posts) is the only working architecture, verified by the reddit and
  whatismybrowser captures.

## Next action
None for criterion 3 on this hardware; it is blocked by the GPU driver.
Criteria 1 and 2 are met; criterion 4 (5-minute stability) can still be
measured on the shared-memory path.
