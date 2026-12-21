# Installing a `.bar` on a BlackBerry 10 device over SSH

**Audience:** an LLM agent or engineer who needs to install a `.bar` package on a rooted
BB10 10.3.x device (verified on a Classic, OS 10.3.3.3216) with no GUI and no desktop
installer.

**Summary:** there is no `barinstall`, `blackberry-nativepackager`, or `appinst` binary
on the device. The system installer is a PPS service. You install by writing a job file
into a PPS directory and polling it for a result. The `.bar` may already be on the
device or may need to be copied there first.

---

## 1. Prerequisites

- SSH access as root. In this workspace the alias is `bb10root`:
  `ssh bb10root` → root shell on the phone.
  Verify with: `ssh -o BatchMode=yes -o ConnectTimeout=8 bb10root 'echo OK'`
- The `.bar` is a zip archive. Validate it before installing:
  `unzip -l app.bar | head` and
  `unzip -p app.bar META-INF/MANIFEST.MF | grep -E '^(Package-Name|Package-Version):'`
- The device tools are **BusyBox/QNX**, not GNU coreutils. Do **not** rely on `head`,
  `tail`, `sed -i`, `stat -c`, or GNU flags in remote commands. `grep`, `ls`, `cat`,
  `chmod`, `touch`, `rm`, `sleep`, `basename`, `unzip` are safe. Piping to `head` on the
  device fails with `cannot execute`.

---

## 2. The method

The installer watches `/pps/system/installer/upd/current/`. Each job is a plain
key/value text file:

```
action::install
package_location::/var/rootdata/app.bar
extras::
```

Rules that make it work:

| Rule | Why |
|---|---|
| The job file must be readable by the `upd` user | You create it as root. Use `umask 000` + `chmod 666`. |
| The `.bar` must be readable by `upd` | Put it in `/var/rootdata`, or `chmod 644` it wherever it is. |
| `package_location` is a path **on the device**, not a URL | Copy the file over first if needed. |
| Poll for a line starting with `result::` | That is the completion signal. |
| Delete the job file when done | Finished jobs stay in the directory otherwise. |

### 2a. If the `.bar` is already on the device

```sh
BAR=/accounts/1000/shared/downloads/app.bar    # change to the real path
JOB=/pps/system/installer/upd/current/job.install

ssh bb10root "chmod 644 '$BAR'
umask 000
touch $JOB; chmod 666 $JOB
echo action::install >> $JOB
echo package_location::$BAR >> $JOB
echo extras:: >> $JOB
i=0
while [ \$i -lt 120 ]; do
  grep -q '^result::' $JOB 2>/dev/null && break
  sleep 1; i=\$((i+1))
done
grep -E '^(result|errorstr|actual_version)' $JOB || echo 'timeout'
rm -f $JOB"
```

Leave out `rm -f $JOB` if you want to inspect the full job file afterwards.

### 2b. If the `.bar` is on your workstation

Copy it to `/var/rootdata` first (that path is writable by root and readable after
`chmod 644`), then run the same job:

```sh
scp -q /local/path/app.bar bb10root:/var/rootdata/app.bar
ssh bb10root "chmod 644 /var/rootdata/app.bar
umask 000
JOB=/pps/system/installer/upd/current/job.install
touch \$JOB; chmod 666 \$JOB
echo action::install >> \$JOB
echo package_location::/var/rootdata/app.bar >> \$JOB
echo extras:: >> \$JOB
i=0
while [ \$i -lt 120 ]; do
  grep -q '^result::' \$JOB 2>/dev/null && break
  sleep 1; i=\$((i+1))
done
grep -E '^(result|errorstr|actual_version)' \$JOB
rm -f \$JOB /var/rootdata/app.bar"
```

Note the escaping: within the double-quoted `ssh` command, `$JOB` and `$i` that must be
expanded **on the phone** need `\$`, or unroll the command into a script file instead
(see §4).

---

## 3. Reading the result

A successful install looks like this:

```
actual_version::1.0.0.6
actual_version_id::testMS4wLjAuNiAgICAgICAgICA
result::success
```

- `result::success` — installed/updated.
- `result::failure` — read `errorstr::` in the same job file.
- No `result::` after ~120 s — the installer did not pick up the job; check that the
  job file is readable by `upd` and that the directory is still
  `/pps/system/installer/upd/current`.

**Verify the installed app** (this is the post-install check):

```sh
ssh bb10root 'ls /apps | grep -i <name>'
ssh bb10root 'cat /apps/<pkg>/META-INF/MANIFEST.MF' | \
  grep -E '^(Package-Name|Package-Version|Application-Version):'
```

Folder names are mangled (`com.jbraddockm.trellis.testRel_ckm_trelliscc48304d`), so
match on the package name substring, not the exact directory name.

---

## 4. Reusable script

`install-bar.sh` in the workspace root does the whole flow: validate, copy to
`/var/rootdata`, write the job, poll, print result, clean up.

```sh
#!/bin/sh
# Usage: ./install-bar.sh /path/to/app.bar
set -e
BAR=$1
[ -f "$BAR" ] || { echo "no such file: $BAR" >&2; exit 1; }
NAME=$(basename "$BAR")
REMOTE=/var/rootdata/$NAME
JOB=/pps/system/installer/upd/current/job.$NAME
scp -q "$BAR" "bb10root:$REMOTE"
ssh bb10root "chmod 644 $REMOTE
umask 000
touch $JOB; chmod 666 $JOB
echo action::install >> $JOB
echo package_location::$REMOTE >> $JOB
echo extras:: >> $JOB
i=0
while [ \$i -lt 120 ]; do
  grep -q '^result::' \$JOB 2>/dev/null && break
  sleep 1; i=\$((i+1))
done
grep -E '^(result|errorstr|actual_version)' \$JOB || echo 'timeout waiting for installer'
rm -f $REMOTE $JOB"
```

Run: `./install-bar.sh /path/to/app.bar`

---

## 5. Failure signatures

| Symptom | Cause | Fix |
|---|---|---|
| No `result::` after 120 s | Job unreadable by `upd` (created with restrictive umask) | Recreate with `umask 000; chmod 666` |
| `result::failure`, `errorstr` mentions permission | `.bar` unreadable by `upd` | `chmod 644` the `.bar`, or move it to `/var/rootdata` |
| `sh: head: cannot execute` | Used a GNU/coreutils command on the phone | Drop `head`/`tail`; use `grep`, `cat`, `sed -n` |
| Job file disappears but nothing installed | Another process consumed/cleaned the job dir | Retry with a unique job filename |
| Old version still runs | App not relaunched, or install targeted a different package ID | Check `MANIFEST.MF` `Package-Name`; launch the app again |
| Signature/validation error | Corrupt download or wrong package kind | Re-download; check `unzip -t app.bar` |

---

## 6. Notes and caveats

- Installing **closes the running app**. It returns to its new version when opened.
- Unsigned/dev `.bar` files install fine through this PPS path; no signing step is
  needed for rooted-device personal use.
- `actual_version_id::` is a base64-encoded version string; ignore it unless you need
  the raw build ID.
- The PPS directory occasionally contains unrelated leftovers (e.g. `navdelete`). Do
  not delete files you did not create.
- This is the same mechanism Sachesi/DBBT drive from a desktop, just performed
  directly on the device. It does not require the desktop tools.
- Confirmed working on **BB10 10.3.3.3216, Classic**, with `trellis-1.0.0.6.bar`
  (`com.jbraddockm.trellis`): `result::success`, `actual_version::1.0.0.6`.
