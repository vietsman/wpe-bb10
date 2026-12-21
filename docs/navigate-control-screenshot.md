# Navigating, controlling and screenshotting a BB10 device

A reusable playbook for an LLM agent working with BlackBerry 10 devices over SSH.
Every command below was run successfully on at least one of the project devices.

## 1. Devices and access

| Alias | Address | Notes |
|---|---|---|
| `bb10root` | `169.254.0.1` (USB) | root, automated testing |
| `bb10wireless` | `192.168.0.99` | Wi-Fi, current reference device |
| `bb10webkit` | `192.168.0.98` | Wi-Fi |

SSH config (`~/.ssh/config`) supplies user `root`, port 22 and key
`~/.ssh/id_rsa4x`. Always test connectivity first:

```sh
timeout 8 ping -c 1 192.168.0.98
timeout 12 ssh -o ConnectTimeout=5 bb10webkit 'echo ok; uname -a'
# QNX BLACKBERRY-9395 8.0.0 ... MSM8960... armle
```

If SSH refuses or times out, the phone is rebooting or off. Do not retry in a
loop; check ping, then wait for the device to come back.

## 2. The phone shell is limited

Always start remote commands with a usable PATH:

```sh
export PATH=/proc/boot:/bin:/usr/bin:/base/usr/bin:$PATH
```

Many familiar tools are missing (`head`, `tr`, `strings`, `printf`, `ps`,
`timeout`). Rules:

- Use `pidin` instead of `ps`:
  - `pidin ar` - process list (pid + name)
  - `pidin -p <pid> -F "pid=%a name=%N args=%A"` - details
  - `pidin -p <pid> env` - environment
  - `pidin ar | awk '$2 == "weblauncher" {print $1}'` - pid selection
- Do filtering (`grep`, `sed`, `awk`) on the host or with tools known to exist.
- `slay -f <pid>` kills a process.
- Quote carefully: the remote shell is plain `sh`.

## 3. Deploying helper binaries

`/tmp` is writable; executables copied there must be trusted first:

```sh
scp -q engine/build/bb10-tap bb10root:/tmp/
ssh bb10root 'export PATH=/proc/boot:$PATH; /proc/boot/pathtrust /tmp/bb10-tap; /tmp/bb10-tap 360 300'
```

- Without `pathtrust` the shell reports `Operation not permitted`.
- Which form works varies by device: on bb10wireless a plain absolute path
  worked (`/proc/boot/pathtrust /tmp/bb10-tap`), while the `!`-scoped form was
  rejected.  Try the plain path first; `!/path` is the alternative.
- A file whose inode was refused stays refused; copy it again under a new name
  if needed.

## 4. Launching apps

Use the launcher PPS control object:

```sh
ssh bb10root '{ echo "msg::start"; echo "dat::<package>,ORIENTATION=0"; echo "id::agent1"; } \
  | /base/usr/bin/ppsreq /pps/services/launcher/control?wait'
# @control
# res::start
# id::agent1
# dat::<pid>
```

The package name is the installed directory name under `/apps`, for example
`io.github.browser2026.browser.testRel_026_browserc5b3fca1`. List with `ls /apps`.

Important: a `launcher/control` start starts the process but does **not** always
make it the foreground app. Check navigator state:

```sh
cat /pps/services/navigator/state | grep -E "isDeviceLocked|ePage|fullscreen|curr_window"
```

- `fullscreen::<pid>` is the app on screen.
- If your new pid is not `fullscreen`, the app runs in the background. Ask the
  person to tap the app icon, or bring it to front through the UI.
- `isDeviceLocked::screenLocked|passwordLocked|notLocked` tells you whether
  input will reach apps at all.

## 5. Stopping only your app

Never kill every `weblauncher`/`webkit-child-launcher`: the stock browser and
other WebKit apps share those names.

```sh
p=$(cat /tmp/browser2026.pid 2>/dev/null)
[ -n "$p" ] && slay -f "$p"
```

For the stock browser, kill its specific pid or leave it alone.

## 6. Injecting touch input

Tools live in `engine/tools/`, prebuilt in `engine/build/`:

- `bb10-tap <x> <y>` - tap at display coordinates.
- `bb10-swipe <x1> <y1> <x2> <y2>` - drag/swipe.
- `bb10-key <keysym-hex> [scan]` - key down/up (e.g. `ff0d` = Enter, `ff1b` = Esc).

Coordinates are in the 720x720 panel space (Classic). Examples:

```sh
/tmp/bb10-tap 360 680          # tap the URL bar
/tmp/bb10-swipe 360 700 360 150 # swipe up
/tmp/bb10-key 62               # 'b' key down/up
```

Caveats:

- Taps go to whatever is on top: lock screen, home screen, IME, or a dialog.
  Confirm app state with `navigator/state` first.
- When the virtual keyboard is up it covers the lower part of the screen; taps
  there hit the keyboard.
- Tapping the home/app grid launches icons; that is useful for bringing an app
  to the foreground.
- On a locked device, injected taps reach `sys.navigator`, not your app.

The tools are built in the project's Docker toolchain:

```sh
docker exec -i bb10-wpe-dev bash -lc \
  '/opt/bb10-cxx20/bin/bb10-clang -mthumb -O2 /engine/tools/bb10-key.c \
   -o /engine/build/bb10-key -lscreen'
```

(`bb10-tap.c`, `bb10-swipe.c`, `bb10-key.c` are in `engine/tools/`.)

## 7. Taking screenshots

`engine/tools/bb10-screenshot.c` (root only) reads the composited panel:

```sh
# build (host)
engine/scripts/build-screenshot.sh

# deploy
scp -q engine/build/bb10-screenshot bb10root:/tmp/
ssh bb10root 'export PATH=/proc/boot:$PATH; /proc/boot/pathtrust !/tmp/bb10-screenshot'

# capture
ssh bb10root '/tmp/bb10-screenshot /tmp/shot.ppm'
# screenshot: /tmp/shot.ppm (720x720)

# retrieve
scp bb10root:/tmp/shot.ppm /tmp/shot.ppm
```

The output is a raw PPM (`P6`, 720x720). Convert to PNG on the host (no
ImageMagick required) with a small script:

```python
# ppm2png.py  usage: python3 ppm2png.py in.ppm out.png
import sys, struct, zlib

def read_ppm(path):
    data = open(path, 'rb').read()
    fields, index = [], 0
    while len(fields) < 4:
        while data[index:index+1].isspace(): index += 1
        if data[index:index+1] == b'#':
            while data[index:index+1] not in (b'\n', b''): index += 1
            continue
        start = index
        while not data[index:index+1].isspace(): index += 1
        fields.append(data[start:index])
    index += 1
    magic, width, height, maxval = fields[0], int(fields[1]), int(fields[2]), int(fields[3])
    if magic != b'P6' or maxval != 255: raise SystemExit('unsupported PPM')
    return width, height, data[index:index+width*height*3]

def write_png(path, width, height, rgb):
    stride = width * 3
    raw = b''.join(b'\x00' + rgb[y*stride:(y+1)*stride] for y in range(height))
    def chunk(kind, payload):
        return (struct.pack('>I', len(payload)) + kind + payload
                + struct.pack('>I', zlib.crc32(kind + payload) & 0xffffffff))
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n'
        + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
        + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))

w, h, rgb = read_ppm(sys.argv[1])
write_png(sys.argv[2], w, h, rgb)
print(sys.argv[2], w, h)
```

If the display is locked or off, the capture still works but only shows the
lock screen / black panel. Screenshots cost many tokens when read by an LLM;
crop and scale first if only a region matters.

## 8. Screenshots and input on the Android emulator (comparison workflow)

For UI matching against Android builds (Lumina):

```sh
adb devices                       # emulator-5554
adb shell wm size                 # Physical size: 720x720
adb shell wm density              # 280
adb shell input tap 360 680
adb shell input text "example.com"
adb shell input keyevent 66        # Enter
adb exec-out screencap -p > /tmp/shot.png
```

Use `adb forward tcp:<port> tcp:8765` to reach engine services on the
emulator; never point a host port that is SSH-forwarded to a phone at the same
number.

## 9. Logs and diagnostics

```sh
# all recent logs
slog2info | tail -50
# one component (buffer name prefix)
slog2info -b navigator | tail -20
slog2info -b sys.keyboard | tail -20
# browser console lines
slog2info | grep -E "weblauncher\.[0-9]+"
# engine log (dev runtime)
tail -50 /accounts/1000/shared/misc/bb10-wpe/tmp/bb10-engine.log
# app-bundled engine log
tail -50 /accounts/1000/appdata/<package>/data/tmp/bb10-engine.log
```

Crash/reset forensics:

- `/var/log/system.info` - reset history (`Reset Cause = 0x00000100 kernel`
  means a kernel fault, `user_power_key` means a manual reset).
- `/var/log/kringbuffer_reset_preserved.tmp` - preserved kernel panic ring.
- `/var/log/*.core` - process core dumps.

## 10. Port forwarding to services on the phone

```sh
ssh -f -N -L 18765:127.0.0.1:8765 bb10root
curl -s http://127.0.0.1:18765/health
```

Always replace an existing forward for the port (`pkill -f "ssh -f -N -L 18765:"`)
before creating a new one; a stale forward silently points at another device.

## 11. Screen timeout

The BB10 screen turns off after about 5 minutes of inactivity.  A screenshot
of a sleeping display shows the last composited frame or black, and taps go to
the wake-up path instead of the app.  Keep device work inside one short run,
tap something to wake it if needed, and re-check
`/pps/services/navigator/state` before trusting a capture.

## 12. Safety rules

- Never reboot or power off a device without the person's approval.
- Do not kill system processes (`sys.navigator`, `launcher`, `power_brain`).
- Do not run `bb10-screenshot` unless asked to inspect the screen; captures are
  privacy-sensitive and expensive.
- A kernel reset is not an app crash; read `/var/log/system.info` and the
  preserved kernel ring before blaming the app.
- Two phones can be locked or busy; check `navigator/state` before concluding a
  command "did nothing".
