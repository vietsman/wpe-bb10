#!/bin/bash
# WPE WebKit 2.54.4 for BB10: WPEPlatform, Skia CPU raster, SHM buffers.
# Builds libWebKit, WebProcess and NetworkProcess.
set -euo pipefail
SRC=/cache/src/wpewebkit-final
BUILD=${WPE_BUILD_DIR:-/cache/build/wpe-final}
PREFIX=/opt/bb10-wpe
J=${JLEVEL:-4}
OPT=${WPE_OPT:-O2}
LTO_FLAGS=
if [ "${WPE_LTO:-0}" = "1" ]; then
    LTO_FLAGS=-flto=thin
fi

export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig"

cmake -S "$SRC" -B "$BUILD" -G Ninja \
    -DPORT=WPE \
    -DCMAKE_TOOLCHAIN_FILE=/engine/docker/bb10-cxx20-wpe.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$PREFIX" \
    -DCMAKE_LIBRARY_PATH="$PREFIX/lib" \
    -DCMAKE_INCLUDE_PATH="$PREFIX/include" \
    -DLIBXML2_INCLUDE_DIR="$PREFIX/include/libxml2" \
    -DLIBXML2_LIBRARY="$PREFIX/lib/libxml2.a" \
    -DSQLite3_INCLUDE_DIR="$PREFIX/include" \
    -DSQLite3_LIBRARY="$PREFIX/lib/libsqlite3.a" \
    -DHarfBuzz_INCLUDE_DIR="$PREFIX/include/harfbuzz" \
    -DHarfBuzz_LIBRARY="$PREFIX/lib/libharfbuzz.a" \
    -DJPEG_INCLUDE_DIR="$PREFIX/include" \
    -DJPEG_LIBRARY="$PREFIX/lib/libjpeg.a" \
    -DJPEG_LIBRARY_RELEASE="$PREFIX/lib/libjpeg.a" \
    -DPNG_PNG_INCLUDE_DIR="$PREFIX/include" \
    -DPNG_LIBRARY="$PREFIX/lib/libpng16.a" \
    -DPNG_LIBRARY_RELEASE="$PREFIX/lib/libpng16.a" \
    -DICU_ROOT="$PREFIX" \
    -DICU_INCLUDE_DIR="$PREFIX/include" \
    -DICU_UC_LIBRARY="$PREFIX/lib/libsicuuc.a" \
    -DICU_UC_LIBRARY_RELEASE="$PREFIX/lib/libsicuuc.a" \
    -DICU_I18N_LIBRARY="$PREFIX/lib/libsicui18n.a" \
    -DICU_I18N_LIBRARY_RELEASE="$PREFIX/lib/libsicui18n.a" \
    -DICU_DATA_LIBRARY="$PREFIX/lib/libsicudata.a" \
    -DICU_DATA_LIBRARY_RELEASE="$PREFIX/lib/libsicudata.a" \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" \
    -DGLIB_COMPILE_RESOURCES_EXECUTABLE=/usr/bin/glib-compile-resources \
    -DUSE_HEADER_MAPS=OFF \
    -DUSE_LIBBACKTRACE=OFF \
    -DENABLE_INTROSPECTION=OFF \
    -DENABLE_JIT=ON \
    -DENABLE_DFG_JIT=ON \
    -DENABLE_FTL_JIT=OFF \
    -DENABLE_C_LOOP=OFF \
    -DENABLE_WEBASSEMBLY=OFF \
    -DUSE_SYSTEM_MALLOC=ON \
    -DENABLE_WPE_PLATFORM=ON \
    -DENABLE_WPE_LEGACY_API=OFF \
    -DENABLE_WPE_PLATFORM_DRM=OFF \
    -DENABLE_WPE_PLATFORM_WAYLAND=OFF \
    -DENABLE_WPE_PLATFORM_HEADLESS=ON \
    -DENABLE_WPE_PLATFORM_BB10=ON \
    -DENABLE_GPU_PROCESS=OFF \
    -DUSE_LIBDRM=OFF \
    -DUSE_GBM=OFF \
    -DUSE_SKIA=ON \
    -DUSE_AVIF=OFF \
    -DUSE_LCMS=OFF \
    -DUSE_JPEGXL=OFF \
    -DUSE_WOFF2=ON \
    -DENABLE_BUBBLEWRAP_SANDBOX=OFF \
    -DENABLE_VIDEO=OFF \
    -DUSE_GSTREAMER=OFF \
    -DENABLE_WEB_AUDIO=OFF \
    -DENABLE_WEBGL=OFF \
    -DENABLE_MEDIA_STREAM=OFF \
    -DENABLE_MEDIA_RECORDER=OFF \
    -DENABLE_MEDIA_SESSION=OFF \
    -DENABLE_WEB_CODECS=OFF \
    -DENABLE_ENCRYPTED_MEDIA=OFF \
    -DENABLE_PDFJS=OFF \
    -DENABLE_SPELLCHECK=OFF \
    -DENABLE_XSLT=OFF \
    -DENABLE_SPEECH_SYNTHESIS=OFF \
    -DENABLE_GEOLOCATION=OFF \
    -DENABLE_NOTIFICATIONS=OFF \
    -DENABLE_GAMEPAD=OFF \
    -DENABLE_ACCESSIBILITY=OFF \
    -DUSE_ATK=OFF \
    -DUSE_MANETTE=OFF \
    -DUSE_LIBHYPHEN=OFF \
    -DUSE_SPIEL=OFF \
    -DENABLE_JOURNALD_LOG=OFF \
    -DUSE_SYSTEM_SYSPROF_CAPTURE=NO \
    -DUSE_SYSPROF_CAPTURE=OFF \
    -DENABLE_WEBDRIVER=OFF \
    -DENABLE_MINIBROWSER=OFF \
    -DENABLE_API_TESTS=OFF \
    -DENABLE_LAYOUT_TESTS=OFF \
    -DUSE_GCRYPT=ON \
    -DWPE_QNX_LINK_LIBRARIES="$PREFIX/lib/libfontconfig.a;$PREFIX/lib/libfreetype.a;$PREFIX/lib/libpng16.a;$PREFIX/lib/libjpeg.a;$PREFIX/lib/libwebp.a;$PREFIX/lib/libsharpyuv.a;-Wl,--whole-archive;$PREFIX/lib/libwoff2common.a;$PREFIX/lib/libwoff2dec.a;$PREFIX/lib/libbrotlidec.a;$PREFIX/lib/libbrotlicommon.a;-Wl,--no-whole-archive;$PREFIX/lib/libharfbuzz-icu.a;$PREFIX/lib/libsicuuc.a;$PREFIX/lib/libsicudata.a;intl;socket;iconv;z;m;screen" \
     -DCMAKE_EXE_LINKER_FLAGS="-Wl,-rpath-link,$PREFIX/lib -Wl,-rpath-link,/opt/bb10-sdk/target/qnx6/armle-v7/lib $LTO_FLAGS" \
     -DCMAKE_SHARED_LINKER_FLAGS="$LTO_FLAGS" \
     -DCMAKE_C_FLAGS="-mthumb -mfpu=neon -mfloat-abi=softfp -$OPT $LTO_FLAGS" \
     -DCMAKE_CXX_FLAGS="-mthumb -mfpu=neon -mfloat-abi=softfp -$OPT $LTO_FLAGS"

cmake --build "$BUILD" --target WebKit WebProcess NetworkProcess -j"$J"

echo "WPE WebKit built in $BUILD"
ls -lh "$BUILD"/lib/lib*.so* 2>/dev/null | head
