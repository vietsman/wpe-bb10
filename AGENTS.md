# Browser10 project instructions

- Commit work on the current experiment branch as you go (do not leave changes uncommitted); the user explicitly removed the "leave changes uncommitted" rule for this repo.
- Document every change and measurement in `PROGRESS.md` and `.agent/notes.md` immediately, because agent context is small and memory is lost between sessions.
- The authoritative WPE build source is `engine/.cache/src/wpewebkit-dfg/`; keep `engine/direct-rendering/` snapshots in sync for files changed there.
- Always slay all app processes (`app/native/browser`, `WPEWebProcess`, `WPENetworkProcess`, `io.github.browser10`) before pushing libs or installing a `.bar`; the app icon is greyed out while any process remains.
- Phone under test: `blackberry-9395` (192.168.0.91). Do not touch other phones.
- Never kill system services; only slay the app's own processes.
