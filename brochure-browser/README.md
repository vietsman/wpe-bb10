# Brochure

A BlackBerry 10 browser: a Cascades host process plus the WPE WebKit engine.
Every visible pixel is rendered by WPE; the host only provides the application
window, input plumbing and process supervision.

## Layout

Standard BB10 Cascades app layout:

```text
brochure-browser/
  brochure.pro                  Cascades app project
  bar-descriptor.xml          app id ca.brewberry.brochure, entry brochure
  resources.rx                stock resource catalog
  src/
    main.cpp                  host: engine process, singleton, VKB, keys, touches
  assets/
    main.qml                  ForeignWindowControl hole + startEngine
    app_icon_browser.png
    ca_browser.png
    ca_browser_private.png
    brochure/                   our UI (index.html, browser.js, styles/, assets/,
                              locales/, extensions/); it started as the stock
                              BB10 chrome and is now our code
  engine/                     PREBUILT WPE runtime prefix (lib/, libexec/,
                              share/...) and bb10-engine; inputs, not source
  tools/
    stage-runtime.sh          copies artifacts into the package; never builds
    inline-ui.py              single-file UI packaging helper
  build.sh
  buildid.txt
  build/                      generated staging tree and Brochure.bar
```

## Build

```sh
brochure-browser/build.sh
```

The WPE runtime and `bb10-engine` are **inputs**, not built here.  Drop the
prebuilt artifacts at the app root: `engine/` for the runtime and
`engine/bb10-engine` for the engine process, or point the build at them with
`BB10_WPE_PREFIX` / `BB10_ENGINE_BINARY`.

Compiling/packaging the app requires the `yamsergey/bb10-ndk:0.6` image.
The WPE runtime is not built here; only the NDK image is needed for this app.

## Status

The app is being rebuilt from scratch: blank Cascades host, then the UI under
`assets/brochure/` (formerly the stock BB10 chrome) is restructured.  The
WPE engine arrives only as prebuilt artifacts.
