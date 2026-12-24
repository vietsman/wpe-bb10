# 2026-12-24 05:14:34 GMT kernel reset on blackberry-9395 during reddit.com load

Trigger: API call `loadURL(id=1, https://www.reddit.com/)` in the running
Browser10 self-app (direct quad path). The call returned `load OK`; the next
status query timed out as the phone reset itself.

Evidence:
- `/var/log/system.info`: Reset 13, Reset Cause = `0x00000100 kernel`,
  Reset Initiator = `procnto-smp-instr`, Boot Reason = 5 system reset,
  time of reset = Thu Dec 24 05:14:34 GMT 2026.
- `slog2info -r`: reset-cause logged `HW_RESET_AP_WD`,
  `reset-cause: kernel panic/watchdog reset detected, save logs and initiate hard reset`,
  `quip is disabled, won't save logs`; boot-time memory `FreeMem:1825MB/2048MB`.
- `kringbuffer_reset_preserved.tmp`: `Shutdown[0,0] S/C/F=5/4/3` with
  faulting instruction `fe17609c (vm_pageio@301)`, active aspace
  `proc/boot/devb-sdmmc-rim-msmsdcc` (same `vm_pageio@301` signature as the
  2026-12-13/14 incidents in `engine/docs/INCIDENT-2026-12-13.md` and
  `INCIDENT-2026-12-14.md`).
- App log ends normally after `BB10 quad: presenter ready ...`; no app fatal
  crash or WPE abort line.

No reboot/remount/kill-system-service command was issued. The only action
before the reset was the API loadURL call.

## Second reset (after reloading reddit)

On 2026-12-24 05:22:51 GMT, reloading https://www.reddit.com/ in a freshly
launched app on the same device reset the phone again (~3-6 s after load OK).
The URL had reached the reddit js_challenge redirect page when the phone
disappeared.

Evidence (`reset2-*` files):
- Reset Cause = `0x00000100 kernel` at 05:22:51 GMT, initiator
  `procnto-smp-instr`; reset-cause logged `HW_RESET_AP_WD`,
  `kernel panic/watchdog reset detected, save logs and initiate hard reset`;
  hard reset (`0x505`) at 05:22:52.
- `reset2-kringbuffer.tmp`: same `Shutdown[0,0] S/C/F=5/4/3`, faulting
  instruction `fe17609c (vm_pageio@301)`, active aspace
  `proc/boot/devb-sdmmc-rim-msmsdcc`.
- Faulting thread this time: `[1]PID-TID=14270499-6` =
  `.../app/native/libexec/wpe-webkit-2.0/WPENetworkProcess` (the app's network
  process, thread 6).
- App log ends normally after `BB10 quad: presenter ready ...`; no userspace
  crash/abort.

This repeats the same QNX kernel page-I/O assertion on the second reddit load.
The local alternating-color page ran for a 5-minute soak without a reset on
this device; the failure correlates with a page/network load touching runtime
pages mapped from eMMC while the SDMMC driver is doing page I/O.
