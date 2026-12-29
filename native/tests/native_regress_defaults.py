"""Fresh native workspaces use one attributable testcase; legacy templates stay unchanged."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
CLI = Path(sys.argv[1]).resolve()

def generate(destination, template=None):
    cmd = [str(CLI), "-f", str(ROOT / "examples" / "demo_alu.sv"), "-o", str(destination)]
    if template:
        cmd += ["-t", str(template)]
    subprocess.run(cmd, check=True, capture_output=True, timeout=30)
    make = (destination / "sim" / "Makefile").read_text(encoding="utf8")
    matches = re.findall(r"^REGRESS_TCS\s*:?=\s*(\S+)\s*$", make, re.M)
    assert len(matches) == 1, matches
    return matches[0]

with tempfile.TemporaryDirectory(prefix="svut-regress-default-") as tmp:
    p = Path(tmp)
    assert generate(p / "native") == "tc_sanity"
    assert generate(p / "legacy", ROOT / "templates") == "all"
    print("native tc_sanity and explicit frozen legacy all preserved")
