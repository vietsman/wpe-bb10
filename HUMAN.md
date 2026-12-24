# HUMAN

Actions that need a human, batched. Remove an item once done.

## Waiting
- Nothing blocking. Criterion 3 is verified on `blackberry-9395`; the
  `Browser10Self` test app is left in the foreground showing the flashing
  alternating-color page (stop it from the phone's running-apps view if you
  want the home screen back).

## Notes (direct-render track)
- Panel screenshot caveat: the root `bb10-screenshot`/`screen_read_display`
  capture returns black for the direct EGL child window on the final build
  (it captured colors earlier only while the UI SHM window was still being
  posted). Use the logs in `PROGRESS.md` and a human look at the phone.
- `screen_post_window` returns `EBUSY` when the app is background/locked and
  `rc=0` when foreground; this is expected.
- The Classic has a physical keyboard, so there is no on-screen keyboard to
  verify on this device. The engine's V 1/V 0 channel stays for touch-only
  models (Z10/Z30/Leap/Passport).

## Resolved earlier (kept for reference)
- Display wake, build-machine reachability, the old bb10old/bb10webkit
  runtime mismatch, and the `wpe-bb10` repo-origin question from earlier
  sessions are no longer blockers for the criterion-3 work; current device
  is `blackberry-9395`.
