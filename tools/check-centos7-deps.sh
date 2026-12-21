#!/usr/bin/env bash
# Read-only prerequisites inventory for the default CentOS 7 native source build.
# Run: bash tools/check-centos7-deps.sh
set -u
export LC_ALL=C
missing=0
report() {
    printf 'MISSING  %s\n' "$*"
    missing=$((missing + 1))
}
need() {
    if command -v "$1" >/dev/null 2>&1; then
        printf 'OK       %s\n' "$1"
    else
        report "$1"
    fi
}
arch=$(uname -m)
glibc=$(getconf GNU_LIBC_VERSION 2>/dev/null || true)
printf 'Target: %s / %s\n' "$arch" "${glibc:-unknown}"
[[ "$arch" == x86_64 ]] || report 'x86_64 target required'
[[ "$glibc" == 'glibc 2.17' ]] || report 'glibc 2.17 required by the current CentOS 7 preset'

for tool in cmake ctest ninja make readelf strip patchelf realpath tar xz perl pkg-config sha256sum; do
    need "$tool"
done
if command -v python3.12 >/dev/null 2>&1; then
    python3.12 --version
    python3.12 -B -c 'import lzma, ssl; print("OK       Python lzma and ssl")' 2>/dev/null ||
        report 'Python 3.12 must start and be able to import lzma and ssl'
else
    report 'python3.12'
    if command -v python3 >/dev/null 2>&1; then
        printf 'Found alternative: '; python3 --version
    fi
fi
if command -v cmake >/dev/null 2>&1; then
    banner=$(cmake --version 2>/dev/null | head -n 1)
    printf '%s\n' "$banner"
    if [[ "$banner" =~ ^cmake\ version\ ([0-9]+)\.([0-9]+) ]] &&
       (( BASH_REMATCH[1] > 3 || (BASH_REMATCH[1] == 3 && BASH_REMATCH[2] >= 23) )); then
        :
    else
        report 'working CMake >= 3.23'
    fi
fi

compiler=/opt/rh/devtoolset-10/root/usr/bin
for tool in gcc g++; do
    if [[ -x "$compiler/$tool" ]]; then
        if banner=$("$compiler/$tool" --version 2>/dev/null); then
            printf 'OK       %s: %s\n' "$compiler/$tool" "${banner%%$'\n'*}"
        else
            report "$compiler/$tool cannot start"
        fi
    else
        report "$compiler/$tool (path used by current CentOS 7 build script)"
        if command -v "$tool" >/dev/null 2>&1; then
            printf 'Found on PATH: %s\n' "$(command -v "$tool")"
        fi
    fi
done

if command -v pkg-config >/dev/null 2>&1; then
    for dep in fontconfig freetype2 libpng xcb xcb-cursor xcb-image xcb-keysyms xcb-renderutil xcb-icccm xkbcommon-x11; do
        pkg-config --exists "$dep" || report "Qt source build: pkg-config module $dep"
    done
else
    printf 'SKIPPED  Qt development libraries (pkg-config missing)\n'
fi
runtime=${1:-/usr}
for f in lib64/libxcb-cursor.so.0 lib64/libxcb-icccm.so.4 lib64/libxcb-image.so.0 \
         lib64/libxcb-keysyms.so.1 lib64/libxcb-render-util.so.0 lib64/libxcb-util.so.1 \
         share/licenses/xcb-util-cursor-0.1.2/COPYING share/doc/xcb-util-wm-0.4.1/COPYING \
         share/doc/xcb-util-image-0.4.0/COPYING share/doc/xcb-util-keysyms-0.4.0/COPYING \
         share/doc/xcb-util-renderutil-0.3.9/COPYING share/doc/xcb-util-0.4.0/COPYING; do
    [[ -f "$runtime/$f" ]] || report "$runtime/$f (needed for packaging)"
done
if [[ -z "${DISPLAY:-}" ]]; then
    for tool in xvfb-run Xvfb xauth; do need "$tool"; done
fi
printf '\nMissing or incompatible checks: %d\n' "$missing"
printf 'Inventory only. This does not validate an offline Qt archive or prove the build works.\n'
(( missing == 0 ))
