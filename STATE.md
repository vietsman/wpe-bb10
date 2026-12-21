# STATE

Sole developer: autonomous loop. Update after every result.

## Current phase
Phase 1 - shell, scheme, bridge, engine client.

## Current task
Blocker 1 RESOLVED (2026-12-21). `brochure://` commits and the chrome modules run.
Next: verify the URL submission opens a page in the engine view, then automate
the bridge round trip.

## Device / build facts
- USB phone reachable from the build container: `ssh bb10root` (from inside `bb10-wpe-dev`).
- Build machine: `alex@192.168.0.20`, wake with Wake-on-LAN (34:5a:60:57:5a:87).
- Runtime on the phone: `/accounts/1000/shared/misc/bb10-wpe`.
- Brochure shell: `$D/brochure-shell`; chrome files: `$D/brochure-chrome`.
- Logs: `$D/shell-run.log`, `$D/engine-run.log`.

## Working commands
Build the shell (on the build machine):
```
rsync -a engine/app/ alex@192.168.0.20:~/wpe-bb10/engine/app/
ssh alex@192.168.0.20 'docker exec bb10-wpe-dev bash /engine/app/build.sh'
```
Build the engine (WebKit lib + child processes):
```
engine/scripts/remote-build.sh /engine/scripts/build-wpe-final.sh
```
Deploy engine + run a phone test (scheme|html|data|file):
```
ssh alex@192.168.0.20 'docker exec bb10-wpe-dev sh /engine/scripts/deploy-debug-engine.sh scheme'
```
Deploy shell + run a phone test:
```
ssh alex@192.168.0.20 'docker exec bb10-wpe-dev sh /engine/scripts/deploy-shell.sh scheme'
```
If the build machine is asleep, prefix with `engine/scripts/remote.sh` (WoL + wait).

## Blocker 1 - RESOLVED: root cause and fix
`brochure://` never committed because priority-10 GLib sources were starved.

- `WPEViewBB10` created a `GIdleSource` for frame delivery, attached it at
  priority `RunLoopDispatcher` (0) and returned `G_SOURCE_CONTINUE`.
- GLib's idle source `check()` always returns TRUE; `g_source_set_ready_time(-1)`
  does nothing for idle sources. The source was therefore permanently ready and
  dispatched every loop iteration, starving all lower-priority sources.
- WebKit's URI-scheme stream read runs on `g_input_stream_read_async` with
  `RunLoopSourcePriority::AsyncIONetwork` = 10 on WPE, so its callback never ran
  and the response never reached the web process.
- Fix (`engine/platform/bb10/WPEViewBB10.cpp`): the frame idle is now one-shot
  (`G_SOURCE_REMOVE`, ref cleared in the callback) and recreated on demand by
  `wpeViewBB10ScheduleFrame()`.
- Diagnostic proof (shell probe): with the old code, `idle prio=0` and
  `read prio=0` fired but `idle prio=10` / `read prio=10` never did; after the
  fix, priority-10 sources fire.

## Evidence (on-device, 2026-12-21)
- `brochure: load-changed 0` -> `decide-policy type=2` -> `load-changed 2` -> `load-changed 3`.
- `brochure://chrome/js/main.js:8:16: CONSOLE LOG brochure: bridge ready`
- eval: `{"bridge":"ready","inlineModule":"ok","classic":"yes","contentType":"text/html","href":"brochure://chrome/index.html","hasUrl":true,"readyState":"complete","webkit":true,"errors":[],"handlers":[]}`
- `brochure: loadURL https://example.com/ -> OK` (URL field drove the engine client).
- Second bug fixed on the way: the scheme response must carry
  `Access-Control-Allow-Origin` (ES modules are CORS-mode even on the custom
  scheme); `webkit_uri_scheme_response_set_http_headers` is `(transfer full)`.

## Remaining Phase 1 work
- Confirm the engine view actually navigates to the submitted URL (visual/log).
- Automated bridge round trip: JS -> native -> JS on brochure://.
- Remove the temporary priority probe from `app/native/main.cpp` and the
  BROCHURE hop logging from the engine once no longer needed.

---

## Direct-render track (wpe-bb10) - 2026-12-21

**Phase 5 (direct-render presentation): BLOCKED on display wake.**
Hypothesis: the panel is powered down, not that our window is black.
Evidence: `bb10-screenshot` returns an all-black frame while the group holder's
opaque gray window is mapped; `SCREEN_PROPERTY_POWER_MODE` reads ON
(0x7683) after `bb10-display-on on`; injected gestures no longer wake it.
Disproved hypothesis: stacking is not yet proven either way.

Working commands:
- Runtime deploy (USB phone from the build container):
  `docker exec bb10-wpe-dev sh /tmp/deploy-direct.sh`
- Engine start (GPU env): `docker exec bb10-wpe-dev sh /tmp/start-engine-usb.sh 8765`
- API forward from the Mac: `ssh -f -N -L 18776:127.0.0.1:8765 bb10webkit`
- Panel capture: `bb10-screenshot /accounts/1000/shared/camera/x.ppm`
- Gestures: `bb10-swipe x1 y1 x2 y2` (tap = zero length)
- Display power: `bb10-display-on on|off`

**Phase 7 (memory) continues headless.**

### Phase 7 (memory) results
- Page cache disabled vs enabled: WebProcess data 107M both (controlled re-measure).
  Not a memory win; stock default (on) kept, `BB10_PAGE_CACHE=0` opts out.
- ICU data trim 31.9M -> 16.5M: WebProcess crashed at startup. Reverted; do not retry.
- JSC heap cap 64M: WebProcess data 58M -> 59M (no win), page still loads.
  Not enabled (passthrough defaults empty).
- Conclusion: no further safe memory win found; stability prioritized.

### Phase 8 (repo/docs)
- wpe-bb10 repo synced and pushed at d7d70d9.

### Remaining
- Phase 5 direct-render presentation and phase 4 VKB/animations both need the
  bb10webkit display awake (see HUMAN.md). Panel captures are black while a
  gray holder window is mapped, so the display is asleep, not our window.
