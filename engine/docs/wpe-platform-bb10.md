# `WPEDisplayBB10`: the engine's platform layer

Status: implemented in `engine/platform/bb10/` and built as
`ENABLE_WPE_PLATFORM_BB10` (patch 0044). It is a CPU-only Screen backend; the
headless display remains the G1 test path.

The engine process uses WPEPlatform (2.54 default) with a custom display. There is no
Wayland, DRM, libwpe or WPEBackend-fdo. The display owns Screen windows, input and the
shared-memory frame path.

Entry point:

```c
WPEDisplay* display = wpe_display_bb10_new(groupName, windowId, &error);
wpe_display_connect(display, &error);
```

`groupName` is the host's Screen window group (Cascades
`ForeignWindowControl::windowGroup`); pass `NULL` for a top-level
`SCREEN_APPLICATION_WINDOW`. `windowId` is optional and becomes
`SCREEN_PROPERTY_ID_STRING`.


## Classes

| WPEPlatform class | BB10 subclass | Responsibility |
|---|---|---|
| `WPEDisplay` | `WPEDisplayBB10` | `screen_create_context`, EGL display (later), screens, keymap, create view/toplevel |
| `WPEToplevel` | `WPEToplevelBB10` | one Screen window; geometry, z-order, visibility, group/id |
| `WPEView` | `WPEViewBB10` | receive `WPEBufferSHM`, copy to the Screen buffer, post, input |
| `WPEScreen` | `WPEScreenBB10` | 720x720 (Q10/Classic), refresh rate, sync observer |
| `WPEKeymap` | `WPEKeymapBB10` | Q10/Classic physical key codes -> keysyms/modifiers |
| `WPEInputMethodContext` | `WPEInputMethodBB10` | VKB show/hide, preedit/commit, cursor |

Start with the headless implementation as the template:

```
Source/WebKit/WPEPlatform/wpe/headless/WPEDisplayHeadless.cpp
Source/WebKit/WPEPlatform/wpe/headless/WPEToplevelHeadless.cpp
Source/WebKit/WPEPlatform/wpe/headless/WPEViewHeadless.cpp
```

The minimum viable implementation:

1. `WPEDisplayClass.connect`: `screen_create_context(&ctx, SCREEN_APPLICATION_CONTEXT)`.
2. `create_toplevel`: `screen_create_window_type(&win, ctx, SCREEN_CHILD_WINDOW)`.
   The stock shell passes its `groupId`; set `SCREEN_PROPERTY_GROUP`/join and
   `SCREEN_PROPERTY_ID_STRING` before `screen_join_window_group`.
3. `create_view`: `WPEViewBB10` with the display.
4. `WPEViewClass.render_buffer`: for `WPEBufferSHM`, copy pixels into a Screen buffer,
   `screen_post_window`, then `wpe_view_buffer_rendered` + `wpe_view_buffer_released`.
5. Resize/map/focus: `wpe_view_resized`, `wpe_view_map`, `wpe_view_focus_in`.

## Frames

No DMA-BUF on BB10. Use `WPEBufferSHM`:

- `wpe_buffer_shm_get_data`, `wpe_buffer_shm_get_stride`, `wpe_buffer_shm_get_format`.
- Screen window: `SCREEN_FORMAT_RGBA8888` (or `RGBX8888`), `SCREEN_USAGE_WRITE |
  SCREEN_USAGE_NATIVE`, two buffers.
- Copy row by row; Screen's RGBX memory order is B,G,R,X; swap if the SHM format is RGBA.
- `screen_post_window(win, buf, 1, dirty, 0)` with a full dirty rectangle.
- `buffer_rendered` after the post, `buffer_released` after the copy (the Screen buffer is
  our copy; WebKit can reuse its SHM immediately).
- Damage rectangles are respected by copying only those rows/columns, but the first
  implementation may copy the full frame; measure.

GPU path later: `eglGetDisplay(EGL_DEFAULT_DISPLAY)`, `eglCreateWindowSurface` on a Screen
window created with `SCREEN_USAGE_OPENGL_ES2` and pre-created buffers (BB10 EGL requires
the buffers before the window surface). Load `libEGL.so` first with `RTLD_GLOBAL`.

## Input

- Register a BPS channel on the UI thread: `screen_request_events(ctx)` +
  `navigator_request_events(0)`; drain with `bps_get_event`.
- Touch: `SCREEN_EVENT_MTOUCH_TOUCH/MOVE/RELEASE` with `SCREEN_PROPERTY_POSITION` and
  `SCREEN_PROPERTY_TOUCH_ID` -> `wpe_event_touch_new`.
- Keyboard: `SCREEN_EVENT_KEYBOARD` with `SCREEN_PROPERTY_KEY_SYM`, `KEY_FLAGS`,
  `KEY_MODIFIERS` -> `wpe_event_keyboard_new`.
- Pointer/trackpad: map to `wpe_event_pointer_move/button`.
- Focus: `wpe_view_focus_in/out`; do not let the child window take focus from Cascades
  unless the engine owns the shell window.
- VKB: `WPEInputMethodContext` requests show/hide; use the BB10 `virtualkeyboard_*` BPS
  API and send key/commit events.

## Window model

- Engine process is a child of the shell/UI; it creates `SCREEN_CHILD_WINDOW`s in the
  shell's group. Set `SCREEN_PROPERTY_ID_STRING` to the `ForeignWindowControl` id before
  `screen_join_window_group`.
- Chrome window stays `SCREEN_SENSITIVITY_TEST`; page windows are `SENSITIVITY_ALWAYS`
  when focused. The chrome punches a hole; z-order 1 for pages, 3 for chrome.
- If cross-process group join fails, fall back to a UI-owned Screen window: the engine
  sends SHM frames to the UI over IPC and the UI posts them. Keep the same `WPEView`
  interface; only the presenter changes.
- Overlays: hide the native window and show a snapshot (`screen_create_pixmap`,
  `screen_read_window`) while a menu/sheet/dialog is up, as the video apps do.

## Sizing

Q10 and Classic are 720x720; Passport 1440x1440; Z10/Z30 768x1280/720x1280. The engine
takes the viewport from the shell's `webview.setGeometry`; `WPEScreenBB10` reports the
panel size and refresh. Do not hard-code 720.

## Tests

1. Headless display + `WPEBufferSHM` -> PNG (no Screen).
2. `WPEDisplayBB10` standalone: own window group, full-screen page, touch/keyboard.
3. Embedded: child window in the shell group, hole/z-order, shell touch.
4. Two views (tabs): separate windows, focus and input routing.
5. Rotate/resize, VKB, then performance.
