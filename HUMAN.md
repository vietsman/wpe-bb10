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
## Needed from you (2026-12-21)
- Bring the build machine back: alex@192.168.0.20 is unreachable (WoL sent,
  host answers "Host is down"). It holds the canonical finished WPE runtime.
- bb10old is unreachable after the reboot incident - treat it as lost.
- The black screen on bb10webkit is a runtime mismatch: the phone's original
  runtime was overwritten with local workspace snapshots; every local pair
  fails differently (EGL abort / SIGSEGV). One canonical runtime redeploy from
  the build machine and the app should render.


## Waiting (bb10wireless)
- **Press the power button on bb10wireless.** The panel is blank: captures
  are fully black, the navigator is alive, and injected touches/keys do not
  wake it. Expected after the press: the home screen appears and captures
  stop being black. Then the whatismybrowser.com render can be verified.

## Waiting
- **bb10webkit**: reboot the phone when convenient (it was in a bad GPU/UI
  state after many crashed GL processes). After the reboot I can retest the
  WebProcess abort with a clean driver state.
- **wpe-bb10 repo**: its local .git is gone (the workspace root now tracks it
  as a gitlink). Send me the origin URL if you want me to push the latest
  engine work there, or confirm the outer repo should own these files.
