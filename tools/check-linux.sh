#!/usr/bin/env bash
# Read-only inventory for gen_sv_ut. Do not execute a supplied binary or contact license servers.
set -u
mode=${1:-cli}
project=${2:-.}
exe=${3:-}
usage() {
    echo "Usage: bash tools/check-linux.sh [cli|gui|sim|all] [existing-output-parent] [path-to-gen_sv_ut]"
}
case "$mode" in
    --help|-h) usage; exit 0 ;;
    cli|gui|sim|all) ;;
    *) usage >&2; exit 2 ;;
esac
if (( $# > 3 )); then usage >&2; exit 2; fi
errors=0
info() { printf '[INFO] %s\n' "$*"; }
warn() { printf '[CHECK] %s\n' "$*"; }
fail() { printf '[FAIL] %s\n' "$*"; errors=$((errors+1)); }
present() { command -v "$1" >/dev/null 2>&1; }
os=$(uname -s)
arch=$(uname -m)
info "$mode | $os $arch | kernel $(uname -r)"
[[ "$os" == Linux && "$arch" == x86_64 ]] || fail "Target is Linux x86_64"
if [[ -r /etc/os-release ]]; then grep '^PRETTY_NAME=' /etc/os-release; fi
libc=$(getconf GNU_LIBC_VERSION 2>/dev/null) || libc=''
if [[ -n "$libc" ]]; then info "$libc"; else warn 'glibc unknown, check ABI manually'; fi
info "CPUs $(getconf _NPROCESSORS_ONLN 2>/dev/null || echo '?') | locale $(locale charmap 2>/dev/null || echo '?')"
if [[ -r /proc/meminfo ]]; then grep -E '^Mem(Total|Available):' /proc/meminfo; fi
check_mount() {
    local opts
    if present findmnt && opts=$(findmnt -n -o OPTIONS -T "$1" 2>/dev/null); then
        if [[ ",$opts," == *,noexec,* ]]; then fail "$2 mount has noexec"; fi
    else
        warn "Check $2 mount for noexec manually"
    fi
}
if [[ -d "$project" && -w "$project" && -x "$project" ]]; then
    df -Pk -- "$project" | awk 'NR==2 {print "[INFO] Free KiB:",$4}'
    info 'Output parent accessible. Verify quota, rename and rollback on a disposable project.'
else
    fail 'Output parent must exist and allow write and traversal'
fi
if [[ -n "$exe" ]]; then
    if [[ -f "$exe" && -x "$exe" && -r "$exe" ]]; then
        check_mount "$exe" executable
        if present readelf && header=$(LC_ALL=C readelf -h -- "$exe" 2>/dev/null); then
            [[ "$header" == *X86-64* && "$header" == *ELF64* ]] || fail 'Expected x86-64 ELF64'
            info 'Direct dependencies and symbol versions for the specified ELF only'
            LC_ALL=C readelf -dW -- "$exe" | grep NEEDED || :
            abi_checker=$(dirname -- "${BASH_SOURCE[0]}")/check-el7-abi.sh
            if [[ -r "$abi_checker" ]]; then
                bash "$abi_checker" "$exe" || fail 'EL7 ABI check failed'
            else
                warn 'Missing check-el7-abi.sh. Check ABI limits separately.'
            fi
        elif present readelf; then
            fail 'Cannot read ELF header'
        else
            warn 'Install binutils on an inspection host to examine ELF dependencies'
        fi
    else
        fail 'Supplied executable is missing, unreadable or lacks execute permission'
    fi
else
    warn 'No binary supplied. ABI and startup still unverified.'
fi
if [[ "$mode" == gui || "$mode" == all ]]; then
    if [[ -z ${DISPLAY:-} && -z ${WAYLAND_DISPLAY:-} ]]; then
        fail 'No X11 or Wayland display in this session'
    else
        info 'Display configured. Verify connection, Qt platform plugin and Chinese fonts in the GUI.'
    fi
    if [[ -n ${QT_PLUGIN_PATH:-} || -n ${QT_QPA_PLATFORM_PLUGIN_PATH:-} || -n ${LD_LIBRARY_PATH:-} ]]; then
        warn 'Check runtime search paths for conflicts with bundled Qt'
    fi
fi
if [[ "$mode" == sim || "$mode" == all ]]; then
    [[ ! -d "$project" ]] || check_mount "$project" simulation
    for cmd in uvs make sh grep mkdir cp rm find head; do
        present "$cmd" || fail "Current simulation workflow needs $cmd"
    done
    if present make && ! LC_ALL=C make --version 2>/dev/null | grep -q 'GNU Make'; then
        fail 'GNU Make required for existing Makefile'
    fi
    present python3 || warn 'Existing fast compile, regression and report targets default to python3'
    present uvd || warn 'UVD optional for waveform and coverage viewing'
    info 'No license checked out. Verify UVS with an approved smoke test.'
fi
printf '[SUMMARY] %d blocking finding(s). Review CHECK items before deployment.\n' "$errors"
(( errors == 0 ))
