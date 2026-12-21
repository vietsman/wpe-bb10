# Dependency order for WPE 2.54.4 on BB10

This is the build order for the engine. It is deliberately conservative: no Cairo, no
Wayland, no GStreamer, no WebGL, no sandbox, no GPU process. Everything is cross-compiled
with `bb10-cxx20` into `/opt/bb10-wpe` and linked statically unless noted.

## Already done

| Library | Version | Notes |
|---|---|---|
| ICU | 76.1 | host tools + QNX static libs; data in `share/icu/76.1/icudt76l.dat` |
| JavaScriptCore | 2.54.4 | JSC-only, baseline JIT (DFG/FTL off), `-mthumb`, patches 0001–0025 |
| libffi / pcre2 | 3.4.6 / 10.44 | static |
| GLib/GIO/GObject | 2.80.5 | shared |
| libxml2 / SQLite | 2.13.5 / 3.46.1 | static |
| nghttp2 / libpsl / libsoup3 | 1.62.1 / 0.21.5 / 3.4.4 | shared |
| OpenSSL | 3.5.7 | static, no-asm, no-module |
| libgpg-error / libgcrypt / libtasn1 | 1.50 / 1.11.0 / 4.19.0 | static (WPE requires them) |
| FreeType / HarfBuzz / Fontconfig | 2.13.3 / 9.0.0 / 2.15.0 | static |
| libwebp / libepoxy / libxkbcommon | 1.4.0 / 1.5.10 / 1.7.0 | static |
| Brotli / WOFF2 | 1.1.0 / 1.0.2 | static, decoder only |

## Build order

1. **libffi** — GLib's GObject closures. `--host=arm-unknown-nto-qnx6.5.0eabi`.
2. **pcre2** — GLib regex. `--disable-shared --enable-static`.
3. **zlib** — use the SDK or build the pinned copy; WebKit links `-lz`.
4. **GLib** — 2.70 or newer; QNX needs the `eventfd`/`inotify` fallbacks. Disable
   `libmount`, `libselinux`, `systemd`, `gobject-introspection`, tests and docs.
5. **libiconv** — only if GLib/libxml2 need it; the SDK has a partial iconv.
6. **expat** — fontconfig's parser (or use libxml2).
7. **libxml2** — WebKit XML/XSLT and libsoup.
8. **libxslt** — WebKit XSLT.
9. **SQLite** — WebKit storage; build the amalgamation or a recent library. The phone's
   3.8.7 is too old.
10. **libpng**, **libjpeg-turbo**, **libwebp** — WebKit image codecs. WebP `demux` is a
    required WPE dependency.
11. **Freetype** — font rasterizer; use a current 2.13, not the SDK's 0.9.
12. **HarfBuzz** — text shaping, with ICU and Freetype.
13. **Fontconfig** — font discovery; ship a private `fonts.conf` and open fonts.
14. **libepoxy** — GL/EGL dispatch; load `libEGL.so` first with `RTLD_GLOBAL`.
15. **libxkbcommon** — WPEPlatform keymap; provide a private XKB keymap/database.
16. **libgpg-error + libgcrypt** — WebKit's `USE_GCRYPT` path.
17. **libpsl** — libsoup3/public suffix list; use the built-in PSL.
18. **OpenSSL 3.5.7** — TLS; apply the ARM `armcap` patch from the skill docs.
19. **libsoup3** — GLib network API; `-Dhttp2=disabled -Dgssapi=disabled
    -Dbrotli=disabled -Dzstd=disabled`, no introspection.
20. **glib-networking** — GIO TLS; build the OpenSSL backend, not GnuTLS.
21. **WPE WebKit 2.54.4** — WPEPlatform only.

## WPE CMake flags

```sh
-DPORT=WPE
-DCMAKE_TOOLCHAIN_FILE=/opt/bb10-cxx20/share/bb10-cxx20.cmake
-DCMAKE_BUILD_TYPE=Release
-DCMAKE_PREFIX_PATH=/opt/bb10-wpe
-DUSE_HEADER_MAPS=OFF
-DENABLE_JIT=ON -DENABLE_DFG_JIT=ON -DENABLE_FTL_JIT=OFF -DENABLE_C_LOOP=OFF
-DENABLE_WEBASSEMBLY=OFF
-DENABLE_WPE_PLATFORM=ON -DENABLE_WPE_LEGACY_API=OFF
-DENABLE_WPE_PLATFORM_DRM=OFF -DENABLE_WPE_PLATFORM_WAYLAND=OFF
-DENABLE_WPE_PLATFORM_HEADLESS=ON
-DENABLE_GPU_PROCESS=OFF -DUSE_LIBDRM=OFF -DUSE_GBM=OFF
-DENABLE_BUBBLEWRAP_SANDBOX=OFF
-DENABLE_VIDEO=OFF -DENABLE_WEB_AUDIO=OFF -DENABLE_WEBGL=OFF
-DENABLE_MEDIA_STREAM=OFF -DENABLE_ENCRYPTED_MEDIA=OFF
-DENABLE_PDFJS=OFF -DENABLE_SPELLCHECK=OFF -DENABLE_HYPHENATION=OFF
-DENABLE_GEOLOCATION=OFF -DENABLE_NOTIFICATIONS=OFF -DENABLE_GAMEPAD=OFF
-DENABLE_ACCESSIBILITY=OFF -DENABLE_WEBDRIVER=OFF -DENABLE_MINIBROWSER=OFF
-DUSE_SYSTEM_MALLOC=ON
-DCMAKE_C_FLAGS="-mthumb -O2"
-DCMAKE_CXX_FLAGS="-mthumb -O2"
```

Use shared libc++ for the final `libWPEWebKit` + host + `WebKitWebProcess` set
(`-shared-libc++`), and ship `libc++_shared.so.1` in `native/lib`.

## BB10 gaps to expect

- **eventfd**: emulate with `socketpair(AF_UNIX, SOCK_DGRAM)`, as the Chromium port does.
- **memfd_create**: not present; `shm_open` works and WebKit's `SharedMemory` uses it.
- **poll/select**: QNX can lose socket readiness; test libsoup early. Keep a select-based
  fallback and a timeout in the GLib source if needed.
- **inotify**: stub to polling for local file monitors.
- **signalfd/prctl/clone**: absent; disable sandbox/process-name code paths.
- **locale**: only the C locale; ICU carries its own locale data.
- **thread stack**: QNX default stack is small; use 512 KB+ for WTF/JSC threads.
- **mimalloc**: not enabled; the QNX `else()` branch uses system malloc. Test
  `-DUSE_MIMALLOC=ON` only after JSC is stable.
