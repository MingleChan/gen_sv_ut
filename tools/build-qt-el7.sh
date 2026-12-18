#!/usr/bin/env bash
# Run in the EL7 builder, with devtoolset-10 first in PATH and X11 development RPMs.
set -euo pipefail
archive=$(realpath "${1:?Expected qtbase-everywhere-src-6.5.3.tar.xz}")
work=${2:?Expected a dedicated build directory}
echo "df2f4a230be4ea04f9798f2c19ab1413a3b8ec6a80bef359f50284235307b546  $archive" | sha256sum -c -
mkdir -p "$work"
cd "$work"
src=qtbase-everywhere-src-6.5.3
if [[ ! -d $src ]]; then tar -xf "$archive"; fi
cmake -S "$src" -B qt -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PWD/sdk" \
    -DFEATURE_xcb=ON -DFEATURE_fontconfig=ON -DFEATURE_dbus=OFF \
    -DFEATURE_opengl=OFF -DFEATURE_vulkan=OFF -DFEATURE_icu=OFF \
    -DFEATURE_network=OFF -DFEATURE_sql=OFF -DFEATURE_printsupport=OFF \
    -DFEATURE_glib=OFF -DFEATURE_linuxfb=OFF -DFEATURE_sessionmanager=OFF \
    -DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF -DQT_BUILD_BENCHMARKS=OFF \
    -DFEATURE_system_freetype=ON -DFEATURE_system_png=ON -DFEATURE_jpeg=OFF \
    -DFEATURE_zstd=OFF -DFEATURE_xcb_xlib=OFF
cmake --build qt --parallel "${JOBS:-2}" --target Widgets Concurrent Test QXcbIntegrationPlugin QOffscreenIntegrationPlugin
