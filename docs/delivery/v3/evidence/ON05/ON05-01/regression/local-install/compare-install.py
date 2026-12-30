"""Compare a Linux ELF Studio binary before and after cmake --install."""
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import subprocess
import sys


def elf(path):
    raw = path.read_bytes()
    def readelf(flag):
        return subprocess.check_output(["readelf", "-W", flag, path], text=True,
                                       env=dict(os.environ, LC_ALL="C"))
    build_id, = re.findall(r"Build ID: ([0-9a-f]+)", readelf("-n"))
    dynamic = readelf("-d")
    sections = {}
    for line in readelf("-S").splitlines():
        parts = line.partition("]")[2].split()
        if len(parts) >= 5 and parts[0] in {".dynamic", ".dynstr", ".text"}:
            sections[parts[0]] = list(map(lambda v: int(v, 16), parts[3:5]))
    if len(sections) != 3:
        raise ValueError("unexpected ELF sections")
    masked = bytearray(raw)
    for name in (".dynamic", ".dynstr"):
        start, size = sections[name]
        masked[start:start+size] = bytes(size)
    offset, size = sections[".text"]
    return dict(sha256=sha256(raw).hexdigest(), build_id=build_id, size=len(raw),
                text_sha256=sha256(raw[offset:offset+size]).hexdigest(), sections=sections,
                except_dynamic_and_dynstr=sha256(masked).hexdigest(),
                runpath=re.findall(r"Library runpath: \[(.*?)\]", dynamic),
                dependencies=re.findall(r"Shared library: \[(.*?)\]", dynamic))


before, after = map(elf, map(Path, sys.argv[1:]))
if not before["runpath"] or after["runpath"] or before["sha256"] == after["sha256"]:
    raise ValueError("expected installation to remove this build's RUNPATH")
fields = ["build_id", "size", "text_sha256", "sections", "except_dynamic_and_dynstr", "dependencies"]
if any(not before[key] or before[key] != after[key] for key in fields):
    raise ValueError("build or code differs")
print(json.dumps({"build": before, "installed": after}, indent=2))
