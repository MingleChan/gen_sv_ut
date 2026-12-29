#!/usr/bin/env python3
"""Cross-check real CTest records. Missing/skipped/deselected tests never count as passed.

Input: svut-test-inventory.txt, output of ctest --show-only=json-v1, and an
optional clean CTest --output-junit results.xml. Use separate directories for
each source/config/toolchain. Exit codes: 0 all registered passed; 1 incomplete
or failed; 2 inconsistent input. This is not a product acceptance oracle.
"""
import argparse
import collections
import json
from pathlib import Path
import xml.etree.ElementTree as ET


def ensure(b, message):
    if not b:
        raise ValueError(message)


def unique(seq, what):
    c = collections.Counter(seq)
    ensure(all(c.values()) and all(k and n == 1 for k,n in c.items()),
           f"duplicate/empty {what}: {[k for k,n in c.items() if not k or n != 1]}")
    return set(c)


def reconcile(inventory, listing, junit):
    registered, omitted = {}, {}
    for line in inventory.read_text(encoding='utf-8').splitlines():
        if line.startswith("REGISTERED "):
            _, layer, name = line.split()
            ensure(name not in registered, f"duplicate registered {name}")
            registered[name] = layer
        elif line.startswith("NOT_REGISTERED "):
            name, sep, reason = line[len("NOT_REGISTERED "):].partition(": ")
            ensure(sep and name and reason.strip() and name not in omitted, f"invalid omission: {line}")
            omitted[name] = reason
    ensure(registered, "empty inventory")
    ensure(not (registered.keys() & omitted.keys()), "registered and omitted overlap")
    data = json.loads(listing.read_text(encoding='utf-8'))
    ensure(data.get("kind") == "ctestInfo" and data["version"]["major"] == 1, "not CTest json-v1")
    tests = unique([x["name"] for x in data["tests"]], "ctest discovery name")
    ensure(tests == set(registered), f"discovery vs inventory: missing={sorted(set(registered)-tests)}, extra={sorted(tests-set(registered))}")
    result = {n: "NOT_RUN" for n in tests}
    if junit is not None:
        root = ET.parse(junit).getroot()
        ensure(root.tag in {"testsuites", "testsuite"}, "not a JUnit testsuite")
        entries = root.findall(".//testcase")
        names = unique([x.get("name") for x in entries], "JUnit testcase")
        ensure(names <= tests, f"unknown test in JUnit: {sorted(names-tests)}")
        for tc in entries:
            name = tc.get("name")
            status = tc.get("status", "").lower()
            # CTest writes status=run on successful tests, status=fail/notrun
            # and/or failure/skipped/error child elements on all other results.
            if tc.find("failure") is not None or tc.find("error") is not None or status in ("fail","failed","error"):
                result[name] = "FAIL"
            elif tc.find("skipped") is not None or status in ("notrun","disabled","skipped"):
                result[name] = "SKIPPED"
            elif status == "run":
                result[name] = "PASS"
            else:
                raise ValueError(f"{name}: JUnit missing explicit CTest status=run; actual={status!r}")
    return {
        "registered": len(tests),
        "totals": dict(sorted(collections.Counter(result.values()).items())),
        "execution": dict(sorted(result.items())),
        "omitted": dict(sorted(omitted.items()))
    }


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("inventory", type=Path)
    p.add_argument("discovery", type=Path)
    p.add_argument("junit", nargs="?", type=Path)
    a = p.parse_args()
    try:
        result = reconcile(a.inventory, a.discovery, a.junit)
    except (KeyError, ValueError, OSError, ET.ParseError) as ex:
        p.exit(2, f"INCONSISTENT INPUT: {ex}\n")
    print(json.dumps(result, indent=2, ensure_ascii=False))
    return int(result["totals"].get("PASS", 0) != result["registered"])


if __name__ == "__main__":
    raise SystemExit(main())
