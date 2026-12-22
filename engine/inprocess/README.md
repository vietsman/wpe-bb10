# In-process WebProcess prototype

Goal: run the WebProcess inside the UI process so rendering happens in the
app process (the stock WebKit1 layout), where the EGL surface is the app's
own Screen window and zero-copy presentation is possible.

## What it does
`ProcessLauncherGLib.cpp` (patched copy here): when `BB10_INPROCESS_WEB=1`
and the process type is Web, instead of spawning `WPEWebProcess` it:
- dup2()s the IPC client socket to fd 3 (the fd the WebProcess entry parses),
- starts `WebKit::WebProcessMain(2, argv)` on a g thread
  (the entry is exported from libWPEWebKit - the executable is a thin main),
- reports getpid() and the server socket to the UI process as if a child
  had launched.

## Result (2026-12-22)
The prototype launches the WebProcess in-process, but the UI process then
deadlocks: the main thread sits in REPLY to io-pkt while another thread
waits on a condvar; the engine HTTP server stops responding. This matches
the predicted conflicts (process-wide role flags, shared run loop, double
InitializeWebKit2). Next steps would be to resolve those one by one.
