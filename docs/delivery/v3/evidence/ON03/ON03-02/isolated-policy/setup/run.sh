#!/bin/bash
set -euo pipefail
source /workspace/toolchain/env.sh
g="$TC/guest"
q=$g/local/usr
p=/workspace/qa/wave4/guest-$1
mkdir -p "$(dirname "$p")"
if [[ ! -e "$p" ]]; then
 python3 -B "$g/makeguest.py" "$C" "$p"
 git rev-parse HEAD >"$p/subject"
 git status --short >"$p/status"
fi
test -s "$p/image.cpio.gz"
export LD_LIBRARY_PATH="$q/lib/x86_64-linux-gnu:$LD_LIBRARY_PATH"
timeout 440s nice -n 7 "$q/bin/qemu-system-x86_64" -accel tcg -cpu max -machine pc -nodefaults -net none -display none -monitor none -serial stdio -no-reboot -m 1024 -smp 1 -L "$q/share/qemu" -bios "$q/share/seabios/bios-256k.bin" -kernel "$g"/local/boot/vmlinuz-* -initrd "$p/image.cpio.gz" -append 'console=ttyS0 loglevel=3 panic=1 random.trust_cpu=on' >"$p/serial.log" 2>&1 || { tail -12 "$p/serial.log";exit 1; }
tr -d '\r' <"$p/serial.log" | sed -n '/SVUT_JUNIT_START/,/SVUT_JUNIT_END/{/SVUT_JUNIT/d;p;}' | base64 -d >"$p/results.xml"
tr -d '\r' <"$p/serial.log" | sed -n '/SVUT_UID1000_START/,/SVUT_UID1000_END/{/SVUT_UID1000/d;p;}' | base64 -d >"$p/user.xml"
grep -E 'SVUT_|CTEST_GUEST_EXIT=|Test +#|tests passed|Total Test time|.*[eE]rror[: ]|SKIP' "$p/serial.log"|cut -c1-172|tail -17
python3 -B - "$p" <<'PY'
from pathlib import Path
import xml.etree.ElementTree as ET
import sys
p=Path(sys.argv[1])
raw=(p/'serial.log').read_text()
assert 'CTEST_UID1000_EXIT=0' in raw and 'DENIED foreign-owned registry inode' in raw and 'SKIP ' not in raw
assert 'CTEST_GUEST_EXIT=0' in raw and 'SVUT_FINISHED' in raw
cases=ET.parse(p/'results.xml').findall('.//testcase')+ET.parse(p/'user.xml').findall('.//testcase')
assert len(cases)==2 and {x.attrib['name'] for x in cases}=={'formal_authority_provider_namespace','regress_policy_mapped_authority'}
assert all(x.get('status')=='run' and x.find('skipped') is None and x.find('failure') is None and x.find('error') is None for x in cases)
PY
