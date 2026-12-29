"""Run an authorized synthetic F3 fixture inside a PRIVATE Linux /etc.

No production authority override is added. The real consumer must read its
fixed root-owned path. The host /etc (including any genuine site registry)
is never changed or exposed at the synthetic authority path. Lack of kernel
user/mount namespace support is an explicit environmental skip (77), not a
passed protected-authority test.

Usage: python3 private_authority_namespace.py /absolute/test ...args...
"""
import os
import secrets
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

if len(sys.argv)<2:
    raise SystemExit("command required")
if not sys.platform.startswith("linux") or not shutil.which("unshare"):
    print("private Linux user/mount namespace unavailable",file=sys.stderr)
    sys.exit(77)
parent_namespace=os.readlink("/proc/self/ns/mnt")
probe=subprocess.run(["unshare","-Ur","-m","sh","-c",
    'test "$(id -u)" = 0 && test "$(readlink /proc/self/ns/mnt)" != "$1" && '
    'test "$(stat -c %u /)" = 0 && '
    'mount --make-rprivate /',"svut-ns-probe",parent_namespace],
    capture_output=True,encoding="utf8",timeout=8)
if probe.returncode:
    print("private Linux user/mount namespace unavailable:",probe.stderr.strip(),file=sys.stderr)
    sys.exit(77)

# Only the child in a genuinely distinct namespace mounts anything. Keep
# other system configuration usable via symlinks to a read-only view of the
# original directory, not by copying its contents. Never expose host svut.
with tempfile.TemporaryDirectory(prefix="svut-test-authority-ns-") as tmp:
    original=Path(tmp)/"original"
    original.mkdir()
    program=r'''
set -eu
old="$1"; parent="$2"; nonce="$3"; shift 3
[ "$(id -u)" = 0 ]
[ "$(readlink /proc/self/ns/mnt)" != "$parent" ]
mount --make-rprivate /
mount --bind /etc "$old"
mount -o remount,bind,ro "$old"
mount -t tmpfs -o mode=755,size=16m tmpfs /etc
for p in "$old"/* "$old"/.[!.]* "$old"/..?*; do
    [ -e "$p" ] || [ -L "$p" ] || continue
    name=${p##*/}
    [ "$name" = svut ] || ln -s "$p" "/etc/$name"
done
mkdir -m 755 /etc/svut
[ "$(stat -c '%u' /)" = 0 ]
[ "$(stat -c '%u:%g:%a' /etc)" = 0:0:755 ]
[ "$(stat -c '%u:%g:%a' /etc/svut)" = 0:0:755 ]
[ ! -L /etc/svut ]
(umask 077; printf '%s' "$nonce" > /etc/svut/.fixture-only)
# Consumed ONLY by test harnesses, never by the product authority provider.
export SVUT_TEST_PRIVATE_SITE_NONCE="$nonce"
export SVUT_TEST_PRIVATE_SITE_PARENT="$parent"
exec "$@"
'''
    # Any error after the environment probe is a test failure, not a skip.
    proc=subprocess.run(["unshare","-Ur","-m","sh","-c",program,
        "svut-private-authority",str(original),parent_namespace,secrets.token_hex(32),*sys.argv[1:]])
    sys.exit(proc.returncode if proc.returncode>=0 else 128-proc.returncode)
