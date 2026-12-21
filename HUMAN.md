# HUMAN

Actions that need a human, batched. Remove an item once done.

## Waiting
- Wake the phone's display: the panel capture is black while the app's gray
  holder window is mapped, so the display is asleep, not our window. Tap or
  swipe the phone screen once, then tell me (or just leave it awake).
  Expected result: `bb10-screenshot` returns a non-black frame and I can
  verify the chrome visually and drive injected touches.

## Notes
- The phone's home screen is not a lock screen; the app launcher can be driven
  with injected touches + screenshots (see
  /Users/alex/Parallels/install-bar-over-ssh.md section 7).

## Notes (direct-render track)
- The Classic has a physical keyboard, so there is no on-screen keyboard to
  verify on this device. The engine's V 1/V 0 channel stays for touch-only
  models (Z10/Z30/Leap/Passport).
