#!/usr/bin/env python3
"""Check an isolated Linux replay of the two optional authority fixtures.

The host skip remains a skip. A guest must have the actual CTest stream,
identical test input digests, both JUnit payloads and the negative decisions.
No site qualification is inferred.
"""
import argparse
from base64 import b64decode
import gzip
import hashlib
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET

REPO = Path(__file__).resolve().parents[2]
DEFAULT = REPO / "docs/delivery/v3/evidence/ON03/ON03-02/isolated-policy"


def require(truth, reason):
    if not truth:
        raise ValueError(reason)


def digest(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()


def hashes(path):
    out = {}
    for line in path.read_text().splitlines():
        value, name = line.split("  ", 1)
        require(re.fullmatch("[a-f0-9]{64}", value) and name not in out, "duplicate or invalid digest")
        out[name] = value
    return out


def verify(directory, build=None):
    root = directory.resolve()
    run = root / "final"
    inputs = hashes(run / "inputs.sha256")
    source = (run / "subject").read_text().strip()
    require(re.fullmatch("[a-f0-9]{40}", source), "missing tested commit")
    require(inputs["/init"] == digest(run / "init.sh"), "different guest start script")
    with gzip.open(run / "serial.log.gz", "rt") as stream:
        log = stream.read()
    require(log.count("SVUT_BEGIN\n") == log.count("SVUT_FINISHED\n") == 1 and
            "SKIP " not in log and "Traceback" not in log, "incomplete guest run")
    loaded = {}
    for sha, path in re.findall(r"^([a-f0-9]{64})  (\S+)$", log, re.M):
        require(path not in loaded, f"duplicate loaded path {path}")
        loaded[path] = sha
    for name in ("CTestTestfile.cmake", "svut", "formal_authority_provider_test"):
        matches = [v for k, v in inputs.items() if Path(k).name == name]
        require(matches == [loaded[name]], f"guest booted different {name}")
    for script in ("formal_authority_provider", "private_authority_namespace", "regress_policy_authorized"):
        rel = f"native/tests/{script}.py"
        key, = [path for path in loaded if path.endswith("/" + rel)]
        require(inputs[key] == loaded[key] == digest(REPO / rel), f"different test {rel}")
    matched = hashes(root / "host-binaries.sha256")
    for name in ("svut", "formal_authority_provider_test"):
        require([v for k, v in matched.items() if Path(k).name == name] == [loaded[name]] * 2,
                f"CLI/GUI or isolated build mismatch for {name}")
        if build is not None:
            require(loaded[name] == digest(build / name), f"{name} has changed since this run")

    tests = {}
    for case, marker, xml, exit_key in (
            ("formal_authority_provider_namespace", "UID1000", "user.xml", "UID1000"),
            ("regress_policy_mapped_authority", "JUNIT", "results.xml", "GUEST")):
        start = f"SVUT_{marker}_START\n"
        end = f"SVUT_{marker}_END\n"
        require(log.count(start) == log.count(end) == 1, f"missing JUnit frame for {case}")
        encoded = log.split(start)[1].split(end)[0].replace("\n", "")
        require(b64decode(encoded, validate=True) == (run / xml).read_bytes(), f"JUnit changed for {case}")
        suite = ET.parse(run / xml).getroot()
        entry, = suite.findall(".//testcase")
        require(suite.attrib["skipped"] == suite.attrib["failures"] == "0" and
                entry.get("name") == case and entry.get("status") == "run" and
                all(entry.find(x) is None for x in ("failure", "skipped", "error")), f"bad JUnit {case}")
        exits = re.findall(rf"^CTEST_{exit_key}_EXIT=(\S+)$", log, re.M)
        require(exits == ["0"] and re.search(rf"Test\s+#\d+: {case} \.+ +Passed", log), case)
        tests[case] = float(entry.get("time"))

    for marker in ("DENIED foreign-owned registry inode", "DENIED stale group snapshot after grant withdrawn",
                   "trusted-site positive and commercial qualification/VA02 BLOCKED",
                   "Mapped user namespace F3 refused FULL, actual LIMITED smoke preserved",
                   "actual-icarus-smoke rc 0", "actual-stock-comp rc 0", "actual-cache-receipt rc 0"):
        require(log.count(marker) == 1, f"missing or repeated {marker}")
    for sample in ("not-enrolled", "mapped-strict", "mapped-explicit-allow", "mapped-next-strict",
                   "mapped-inherited-env", "mapped-gui-env-allow"):
        require(log.count(sample + "-regress rc 1\n") == log.count(sample + "-report rc 0\n") == 1, sample)
    return {"commit": source, "seconds": tests, "site_positive": "BLOCKED", "commercial": "BLOCKED"}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("evidence", nargs="?", type=Path, default=DEFAULT)
    parser.add_argument("--build", type=Path, help="additionally require identical current executable bytes")
    args = parser.parse_args()
    print(json.dumps(verify(args.evidence, args.build), indent=2))
