#!/usr/bin/env python3
"""Verify svut-test-inventory.txt accounts for 100% of add_test() entries in CMakeLists.txt."""
import re
import sys
from pathlib import Path

ROOT = Path(sys.argv[1]).resolve()
INVENTORY = Path(sys.argv[2]).resolve()

cmake_text = (ROOT / "CMakeLists.txt").read_text(encoding="utf8")
expected = set()
for m in re.finditer(r"add_test\s*\(\s*NAME\s+([A-Za-z0-9_${}-]+)", cmake_text):
    name = m.group(1)
    if name == "stimulus_layout_${stim_rows}":
        expected.update({"stimulus_layout_2", "stimulus_layout_50"})
    elif name == "triage_studio_${scene}":
        expected.update({"triage_studio_sparse", "triage_studio_large"})
    else:
        expected.add(name)

inv_lines = INVENTORY.read_text(encoding="utf8").splitlines()
registered = set()
omitted = {}
coverage_modes = []
for line in inv_lines:
    if line.startswith("REGISTERED "):
        parts = line.split()
        assert len(parts) == 3, line
        registered.add(parts[2])
    elif line.startswith("NOT_REGISTERED "):
        body = line[len("NOT_REGISTERED "):]
        name, sep, reason = body.partition(": ")
        assert sep and reason.strip(), line
        assert "[req=" in reason, f"missing affected requirement ID in: {line}"
        omitted[name] = reason
    elif line.startswith(("OPTIONAL_COVERAGE ", "COVERAGE_MODE ")):
        coverage_modes.append(line)

overlap = registered & set(omitted)
assert not overlap, f"Tests marked both REGISTERED and NOT_REGISTERED: {sorted(overlap)}"
accounted = registered | set(omitted)
missing = expected - accounted
assert not missing, f"CMake tests missing from svut-test-inventory.txt ({len(missing)}): {sorted(missing)}"
print(f"test_inventory_contract: {len(registered)} registered, {len(omitted)} omitted with reasons, "
      f"{len(coverage_modes)} coverage-mode entries; 0 unexplained gaps across {len(expected)} CMake tests")
