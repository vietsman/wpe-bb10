# Verified fallback configuration

> **Update 2026-12-24:** direct quad presentation now works (criterion 3 PASS)
> with no `glReadPixels` and no CPU copy; see `../direct-rendering/README.md`.
> The shared-memory configuration described here remains the verified
> fallback when direct presentation is disabled.

The configuration that displayed whatismybrowser.com on the Classic panel
(capture: `docs/evidence/whatismybrowser-rendered.png`). Use it whenever a
newer change does not present on screen.

## What it is

- **Presentation**: shared-memory path (the default). The WebProcess renders
  into an FBO, reads the frame back in `sendFrame` with `glReadPixels`
  (`GL_RGBA` - the Adreno driver returns black for `GL_BGRA`) and swizzles it
  into the BGRA `ShareableBitmap`; the UI process copies the bitmap into the
  Screen window buffer and posts it.
- **Direct rendering**: off (`BB10_DIRECT` unset). Direct mode is opt-in and
  did not present reliably on the Adreno driver.
- **JIT / GPU compositing**: on (defaults, no settings disabled).

## Files here

| File | Purpose |
|---|---|
| `start-engine.sh` | full engine environment and startup (the exact fallback env) |
| `app-script.txt` | the debug test app script that reproduces the render |
| `AcceleratedSurface.h/.cpp` | the WebProcess sources of this configuration |
| `WPEDisplayBB10.cpp` | declares the preferred SHM buffer formats (ARGB8888/XRGB8888) - without it the WebProcess bitmap stays white |

## Reproduce

1. Deploy the runtime and the test app:
   `engine/scripts/deploy-phone.sh <ssh-host>`
2. Start the engine: copy `start-engine.sh` to the phone and run it (from
   `/tmp` if `/accounts` execution is refused after a reboot).
3. Write `app-script.txt` to `$D/debug-script.txt` (mode 666, the app runs as
   the app user) and truncate `$D/debug-log.txt`.
4. Tap the Browser10 Debug icon (app grid: swipe up, then swipe left).
5. Capture: `bb10-screenshot /accounts/1000/shared/camera/x.ppm` (run from
   `/tmp` after a reboot), pull the file, `magick` it to PNG.

Expected: the whatismybrowser.com page with its headline, unique URL and
settings rows - not a white or black window.

## Known-good environment summary

`GRAPHICS_ROOT=/base/usr/lib/graphics/msm8960`, `ADRENO=A225`,
`LD_LIBRARY_PATH=$D/lib:/base/usr/lib:/lib`, `WEBKIT_EXEC_PATH`,
`WEBKIT_INJECTED_BUNDLE_PATH`, `ICU_DATA`, `FONTCONFIG_FILE`, `SSL_CERT_FILE`,
`GIO_EXTRA_MODULES`, `HOME`, `TMPDIR`, `BB10_ENGINE_PORT`, `BB10_ENGINE_TOKEN`.
See `start-engine.sh` for the exact values.
