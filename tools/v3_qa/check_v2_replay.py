#!/usr/bin/env python3
"""Audit the three UX00-03 CTest captures offline. Success means consistent evidence, not a green CTest run."""
import argparse
import hashlib
import json
import re
from collections import Counter
from datetime import datetime
from decimal import Decimal
from pathlib import Path
import xml.etree.ElementTree as ET

DEFAULT = Path(__file__).resolve().parents[2] / "docs/delivery/v3/evidence/UX00/UX00-03/physical-replay"
SUBJECT = "036e99d4c9c92e133cd784620f70bd04abe78dff"
MANIFEST = "bfeb60b6180b5715372d7859a4f81db4e39cf0a6a585d23804dd474fd1afc4f5"
ROUNDS = ("full", "recheck", "recheck-aisyntax")
COMMON = "subject status svut-test-inventory.txt discovery.json ctest.log ctest.exit results.xml".split()
EXTRA = {
    "full": "registered.log counts.json counts.exit versions.sha256".split(),
    "recheck": "pyslang.sha256 pyslang.check syntax.log configure.log ninja.log".split(),
    "recheck-aisyntax": "pyslang.sha256 pyslang.check".split(),
}
FILES = [f"{batch}/{file}" for batch in ROUNDS for file in COMMON + EXTRA[batch]]
SWEEP, DRAFT, PANEL = "parameter_sweep_ui", "ai_draft_actual", "ai_draft_panel"
FILES.extend("e07-direct/" + f for f in ("subject", "versions.sha256", "offscreen/test.log",
                                         "offscreen/test.exit", "xcb/test.log", "xcb/test.exit"))
PROBLEMS = {SWEEP: "Timeout", DRAFT: "Failed", PANEL: "Not Run"}


def require(ok, problem):
    if not ok:
        raise ValueError(problem)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def publish(raw):
    """Deterministic text redaction. Preserve testcase identities, messages, times and line order."""
    text = raw.decode("utf-8")
    for suffix, marker in (("svut-v2", "{SOURCE}"), ("build/baseline", "{BUILD}"),
                           ("build/base-e07", "{COPY}"), ("toolchain", "{TOOLCHAIN}"),
                           ("dependencies/python", "{RUNTIME}")):
        text = re.sub(r'/(?:[\w.-]+/)+' + re.escape(suffix) + r'(?=/|\W|$)', marker, text)
    text = text.replace("/tmp/", "{TMP}/")
    text = re.sub(r"QMenu\(0x[0-9a-f]+,", "QMenu({ADDRESS},", text)
    text = re.sub(r'hostname="[a-f0-9]{12}"', 'hostname="{HOST}"', text)
    return re.sub(r"[ \t]+$", "", text, flags=re.MULTILINE).encode("utf-8")


def inputs(folder, original):
    payload = {}
    for path in FILES:
        p = folder / path
        require(p.is_file() and not p.is_symlink() and p.stat().st_size < 1024**2, path)
        payload[path] = p.read_bytes()
    for path, data in payload.items():
        require(publish(data) == data, f"unredacted input {path}")
    manifest = (folder / "sha256.tsv").read_bytes()
    require(digest(manifest) == MANIFEST, "unexpected capture manifest")
    rows = [s.split("\t") for s in manifest.decode().splitlines()]
    require(rows[0] == ["path", "raw_sha256", "published_sha256"]
            and [r[0] for r in rows[1:]] == sorted(FILES), "capture manifest membership")
    for path, raw_hash, public_hash in rows[1:]:
        require(digest(payload[path]) == public_hash, f"changed published file {path}")
        if original:
            src = (original / "baseline-e07" / path.removeprefix("e07-direct/")
                   if path.startswith("e07-direct/") else original / "baseline-physical" / path.removeprefix("full/"))
            raw = src.read_bytes()
            require(digest(raw) == raw_hash and publish(raw) == payload[path], f"raw mismatch {path}")
    return {p: data.decode() for p, data in payload.items()}


def inventory(text):
    registered, absent = {}, {}
    for line in text.splitlines():
        if line.startswith("REGISTERED "):
            _, layer, name = line.split()
            require(name not in registered, "duplicate registered test")
            registered[name] = layer
        elif line.startswith("NOT_REGISTERED "):
            name, reason = line[15:].split(": ", 1)
            require(name not in absent and reason.startswith("SVUT_CLASS_BENCH=OFF;"), "omitted reason")
            absent[name] = reason
    require(len(registered) == 153 and len(absent) == 46 and not (registered.keys() & absent.keys()),
            "registration scope")
    require("installed_native: cli+studio (SVUT_GUI=ON)" in text and
            "project_ir_formal: static-only" in text and "generic_scenario_formal: static-only" in text,
            "GUI and depth boundaries")
    return registered, absent


def properties(test):
    return {p["name"]: p["value"] for p in test["properties"]}


def discovery(data, registered):
    printed = data["full/registered.log"]
    listed = re.findall(r"^\s*Test\s+#(\d+): (\S+)$", printed, re.M)
    full, retry, final = (json.loads(data[f"{b}/discovery.json"]) for b in ROUNDS)
    tests = full["tests"]
    names = [test["name"] for test in tests]
    require(full["kind"] == "ctestInfo" and full["version"]["major"] == 1
            and len(names) == 153 and set(names) == registered.keys(), "discovery vs inventory")
    require(listed == [(str(i), n) for i, n in enumerate(names, 1)]
            and printed.endswith("Total Tests: 153\n"), "CTest -N vs discovery")
    for t in tests:
        require(t["command"] and properties(t)["LABELS"] == [registered[t["name"]]], "test layer/command")
    require([names[i-1] for i in (94, 132, 133)] == [SWEEP, DRAFT, PANEL], "unexpected test numbering")
    sweep, draft, panel = tests[93], tests[131], tests[132]
    require(properties(sweep)["TIMEOUT"] == 240 and
            "QT_QPA_PLATFORM=offscreen" in properties(sweep)["ENVIRONMENT"] and
            sweep["command"][0] == "{BUILD}/parameter_sweep_ui_test", "E07 configuration")
    require(properties(draft)["FIXTURES_SETUP"] == ["W52M03Actual"]
            and properties(panel)["FIXTURES_REQUIRED"] == ["W52M03Actual"]
            and properties(panel)["DEPENDS"] == [DRAFT], "M03 prerequisite")
    # The two later commands may change only the narrowly selected dependency directory.
    argv = draft["command"]
    pos = argv.index("--pyslang-dir") + 1
    require(argv[pos] == "{TOOLCHAIN}/py/lib/python3.12/site-packages", "initial parser root")
    argv[pos] = "{TOOLCHAIN}/pyslang-local"
    require(full == retry == final, "unexpected discovery/configuration drift")
    return names


def results(batch, data, names, registered):
    prefix = batch + "/"
    picked = {"full": names, "recheck": [SWEEP, DRAFT, PANEL], "recheck-aisyntax": [DRAFT, PANEL]}[batch]
    log = data[prefix + "ctest.log"]
    xml = ET.fromstring(data[prefix + "results.xml"])
    cases = xml.findall("testcase")
    require(xml.tag == "testsuite" and xml.get("hostname") == "{HOST}" and
            [e.get("name") for e in cases] == picked, f"{batch} missing, duplicate or reordered JUnit rows")
    starts = re.findall(r"^\s*Start\s+(\d+): (\S+)$", log, re.M)
    require(starts == [(str(names.index(n)+1), n) for n in picked], f"{batch} CTest starts")
    lines = re.findall(r"^\s*(\d+)/(\d+) Test\s+#(\d+): (\S+)\s+\.+\s*(?:\*\*\*)?"
                       r"(Passed|Failed|Timeout|Not Run)\s+([0-9.]+) sec$", log, re.M)
    require(len(lines) == len(cases), f"{batch} incomplete CTest output")
    measured = {}
    for index, (case, line) in enumerate(zip(cases, lines), 1):
        name = case.get("name")
        number = names.index(name)+1
        require(line[:4] == (str(index), str(len(cases)), str(number), name), f"{batch} log ID {name}")
        expected = PROBLEMS.get(name, "Passed") if batch == "full" else (
            PROBLEMS[name] if batch == "recheck" and name in (DRAFT, PANEL) else "Passed")
        status, marker, reason = {
            "Passed": ("run", None, None), "Timeout": ("fail", "failure", "Timeout"),
            "Failed": ("fail", "failure", "Failed"), "Not Run": ("notrun", "skipped", "Fixture dependency failed")
        }[expected]
        flags = [(c.tag, c.get("message")) for c in case if c.tag not in ("system-out", "properties")]
        require(case.get("classname") == name and line[4] == expected and case.get("status") == status
                and flags == ([(marker, reason)] if marker else []), f"{batch} verdict {name}")
        require([(p.get("name"), p.get("value")) for p in case.findall("properties/property")]
                == [("cmake_labels", registered[name])], f"{batch} JUnit layer {name}")
        seconds = Decimal(case.attrib["time"])
        require(abs(seconds - Decimal(line[5])) <= Decimal("0.005") and
                (seconds == 0 if expected == "Not Run" else seconds > 0), f"{batch} duration {name}")
        output = case.findtext("system-out", "")
        if name == SWEEP:
            require("E07 actual mounted UI group edit" in output, "E07 missing interaction")
            if expected == "Timeout":
                require(seconds >= 240 and "QProcess: Destroyed while process" in output, "E07 timeout witness")
        if name == DRAFT:
            witness = {"full": "selected isolated package tree exceeds entry cap",
                       "recheck": "actual local syntax/trajectory validation failed",
                       "recheck-aisyntax": "M03 actual independent spec"}[batch]
            require(witness in output, f"{batch} M03 diagnostic")
        if expected == "Not Run":
            require("Failed test dependencies: ai_draft_actual" in output, "missing fixture reason")
        measured[name] = (expected, str(seconds))
    totals = Counter(s for s, _ in measured.values())
    failed = totals["Failed"] + totals["Timeout"]
    require([int(xml.attrib[k]) for k in ("tests", "failures", "skipped", "disabled")] ==
            [len(cases), failed, totals["Not Run"], 0], f"{batch} suite totals")
    require(f"{len(cases)-totals['Passed']} tests failed out of {len(cases)}" in log and
            data[prefix + "ctest.exit"].strip() == ("8" if failed else "0"), f"{batch} CTest exit")
    return measured, datetime.fromisoformat(xml.attrib["timestamp"])


def parser_files(data, batch):
    lines = data[batch + "/pyslang.sha256"].splitlines()
    files = {}
    for line in lines:
        sha, name = line.split("  ", 1)
        require(name.startswith("./") and name not in files and re.fullmatch("[0-9a-f]{64}", sha),
                "invalid parser file list")
        files[name] = sha
    require([n + ": OK" for n in files] == data[batch + "/pyslang.check"].splitlines(),
            "parser integrity log mismatch")
    return files


def audit(data):
    # These direct probes do not contribute to any CTest totals.
    binaries = data["e07-direct/versions.sha256"].splitlines()
    require(data["e07-direct/subject"].strip() == SUBJECT and len(binaries) == 4 and
            binaries[0] == data["full/versions.sha256"].splitlines()[0] and
            binaries[1].endswith("  {BUILD}/parameter_sweep_ui_test") and
            [s.replace("{BUILD}", "{COPY}") for s in binaries[:2]] == binaries[2:], "E07 copied binaries")
    require(data["e07-direct/offscreen/test.exit"].strip() == "0" and
            "E07 actual mounted UI" in data["e07-direct/offscreen/test.log"] and
            data["e07-direct/xcb/test.exit"].strip() == "134" and
            'name="verifyMenu"' in data["e07-direct/xcb/test.log"] and
            "E07 UI line 125: editing" in data["e07-direct/xcb/test.log"], "E07 direct probe mismatch")
    inv = data["full/svut-test-inventory.txt"]
    for b in ROUNDS:
        require(data[b+"/subject"].strip() == SUBJECT and not data[b+"/status"], f"{b} source identity")
        require(data[b+"/svut-test-inventory.txt"] == inv, f"{b} inventory drift")
    registered, omitted = inventory(inv)
    names = discovery(data, registered)
    runs = [results(b, data, names, registered) for b in ROUNDS]
    require(runs[0][1] < runs[1][1] < runs[2][1], "attempt order")
    first = runs[0][0]
    # Preserve the old tool's broad SKIPPED bin. JUnit gives its specific reason.
    classified = {"Passed": "PASS", "Timeout": "FAIL", "Failed": "FAIL", "Not Run": "SKIPPED"}
    require(json.loads(data["full/counts.json"]) == {
        "registered": 153, "totals": {"PASS": 150, "FAIL": 2, "SKIPPED": 1},
        "execution": {n: classified[s] for n, (s, _) in first.items()}, "omitted": omitted
    } and data["full/counts.exit"].strip() == "1", "initial reconciliation")
    require("nanobind backend module 'nanobind_backend' is not installed" in data["recheck/syntax.log"],
            "missing nanobind diagnosis")
    before = parser_files(data, "recheck")
    after = parser_files(data, "recheck-aisyntax")
    delta = after.keys() - before.keys()
    require(len(before) == 22 and before.items() <= after.items() and len(delta) == 7 and
            all(n.startswith("./nanobind_backend") for n in delta) and
            "./nanobind_backend/_nb_backend_v1.cpython-312-x86_64-linux-gnu.so" in delta,
            "parser file inventory changed beyond the added backend")
    table = ["\t".join(["id", "test", "layer"] + [x for b in ROUNDS for x in (b, b+"_seconds")])]
    for i, name in enumerate(names, 1):
        columns = [x for cases, _ in runs for x in cases.get(name, ("-", "-"))]
        table.append("\t".join([str(i), name, registered[name], *columns]))
    return "\n".join(table) + "\n"


def negative_checks(source):
    """Exercise semantic validation after the original immutable manifest was checked."""
    mutations = [
        ("different commit", "recheck/subject", SUBJECT, "0"*40),
        ("omitted registration", "full/registered.log", "Test  #94:", "Removed  #94:"),
        ("renamed testcase", "full/results.xml", 'name="parameter_sweep_ui"', 'name="ai_draft_actual"'),
        ("promoted timeout", "full/results.xml", 'status="fail"', 'status="run"'),
        ("promoted blocked fixture", "recheck/results.xml", 'status="notrun"', 'status="run"'),
        ("hidden exit code", "recheck/ctest.exit", "8", "0"),
        ("changed dependency", "recheck-aisyntax/discovery.json", "W52M03Actual", "DifferentFixture"),
        ("changed parser", "recheck-aisyntax/pyslang.sha256", "./pyslang/py.typed", "./other/py.typed"),
        ("hidden Xcb failure", "e07-direct/xcb/test.exit", "134", "0"),
        ("merged results", "full/results.xml", source["full/results.xml"], source["recheck-aisyntax/results.xml"]),
    ]
    for label, key, old, new in mutations:
        require(old in source[key], f"unapplied mutation {label}")
        try:
            audit({**source, key: source[key].replace(old, new, 1)})
        except ValueError as err:
            print(f"Rejected {label} ({err})")
        else:
            raise ValueError(f"accepted {label}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", nargs="?", type=Path, default=DEFAULT)
    parser.add_argument("--original", type=Path, help="parent of baseline-physical/ and baseline-e07/ for pre-redaction checks")
    parser.add_argument("--self-test", action="store_true", help="also reject in-memory corruptions")
    options = parser.parse_args()
    records = inputs(options.directory, options.original)
    table = audit(records)
    require(table == (options.directory / "attempts.tsv").read_text(encoding="utf-8"), "per-attempt table differs")
    print(f"{SUBJECT} | 153 registered, 46 not registered (class disabled)")
    print("Full CTest exit 8 | 150 passed, #94 timeout, #132 failed, #133 not run")
    print("Recheck exit 8 | #94 passed, #132 failed, #133 not run")
    print("Parser recheck exit 0 | only #132 and #133 selected, both passed")
    print("Separate E07 direct probes | offscreen 0, Xcb 134 (editor focus)")
    print("Evidence reconciled. No single all-green full run.")
    if options.original:
        print(f"Verified {len(FILES)} original files and their public renditions.")
    if options.self_test:
        negative_checks(records)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, IndexError, TypeError, OSError, ArithmeticError, ET.ParseError) as error:
        raise SystemExit(f"UX00-03 evidence mismatch: {error}")
