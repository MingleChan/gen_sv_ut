#!/usr/bin/env python3
"""Independent replay of saved ON04 evidence. Does not invoke the application."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET

from check_on04_f2_evidence import verify as verify_table

DUTS = ("alu-pipeline", "rv-fifo", "csr-datapath", "round-robin-arbiter", "external-sram")
REQUIRED = {"blueprint_early_ui", "on04_example_error", "on04_receipt", "on04_f2_ui_contract",
            "on03_gui_policy_contract", "table_check_ui", "test_inventory_contract"}


def require(ok, what):
    if not ok:
        raise ValueError(what)


def data(f):
    return json.loads(f.read_bytes())


def sha(f):
    return hashlib.sha256(f.read_bytes()).hexdigest()


def actual_tests(path):
    root = ET.parse(path).getroot()
    cases = root.findall(".//testcase")
    names = {c.attrib["name"] for c in cases}
    require(len(cases) == len(names) and REQUIRED <= names, f"test inventory mismatch: {sorted(REQUIRED - names)}")
    for tc in cases:
        require(tc.get("status") == "run" and not any(tc.find(n) is not None for n in ("failure", "error", "skipped")),
                "failed, incomplete or skipped " + tc.attrib["name"])
    return {c.attrib["name"]: c.findtext("system-out", "") for c in cases}


def physical_example(report, name, fault):
    outer = data(report)
    raw = outer["backend_result"]
    j = raw["judgment"]
    expected = ("fault_reproduced", "FAIL") if fault else ("smoke_pass", "COMPLETE")
    require(outer["schema"] == "svut.blueprint.run.v1" and outer["id"] == name and
            outer["variant"] == ("fault" if fault else "normal"), f"{name}: wrong example")
    require((outer["status"], j["audit"]) == expected and j["qualification"] == "LIMITED"
            and j["smoke_pass"] is not fault and outer["verification_pass"] is not fault and
            not j["formal_pass"] and not outer["formal_signoff"], f"{name}: incorrect result")
    require(raw["actual_level"] == "L1" and raw["backend"]["verified_executable"] and
            raw["backend"]["version"] == "12.0" and not raw["compile_exit_code"], f"{name}: wrong backend")
    files = raw["exported_evidence"]
    require(set(files) == {"simulation.log", "simulation.log.provenance.json", "quick.vcd", "golden-light.sv"},
            f"{name}: missing original evidence")
    for file, digest in files.items():
        require(sha(report.parent / file) == digest, f"{name}: changed {file}")
    require(raw["log"].encode() == (report.parent / "simulation.log").read_bytes() and
            raw["log_sha256"] == files["simulation.log"], f"{name}: evidence not from this run")
    rows = raw["audit"]["obligations"] + raw["audit"]["fields"]
    checked = sum(x["checked"] for x in rows)
    require(checked > 0, f"{name}: zero physical checks")
    if fault:
        require(any(x["diff"] or x["unknown"] for x in rows), f"{name}: no real error")
    else:
        require(all(x["checked"] == x["required"] and not (x["missed"] or x["diff"] or x["unknown"])
                    for x in rows), f"{name}: incomplete checks")
    return checked


def verify_examples(folder, text):
    for name in DUTS:
        for variant in ("normal", "fault"):
            run = folder / "shots" / "raw" / f"{name}-{variant}"
            count = physical_example(run / "result.json", name, variant == "fault")
            require(f'actions "{name}" {variant} ms ' in text, f"{name}: missing visible GUI actions")
            print(f"F1 {name:20s} {variant:6s} checked={count:3d}")
    require("open project round trip" in text and "external scenario changed then restored" in text,
            "missing project isolation or live stale/restore test")
    lost = folder / "on04-example-error-evidence"
    success = data(lost / "success/result.json")
    error = data(lost / "tool-error/result.json")
    for f, obj in (("original-success", success), ("latest-tool-error", error), ("reselected-tool-error", error)):
        require(data(lost / f"{f}-gui-original.json") == obj, f"{f}: record not retained")
    j = error["backend_result"]["judgment"]
    require(j["execution"] == "NOT_STARTED" and j["audit"] == "UNVERIFIED" and j["qualification"] == "UNSUPPORTED"
            and not j["formal_pass"] and not j["smoke_pass"], "tool loss must not retain the preceding pass")
    end = json.loads((lost / "actions.jsonl").read_text().splitlines()[-1])
    require(end["action"] == "finished" and end["latest-tool-error"] and end["real-simulations"] == 1
            and end["separate-records"] == 2 and end["success-preserved"], "incomplete two-record test")


def verify_history(folder, text):
    logs = folder / "on03-gui-policy-evidence"
    rows = [json.loads(line) for line in text.splitlines() if line.startswith('{"') and '"phase"' in line]
    evidence = [row for row in rows if row.get("phase") == "ON04-same-receipt"]
    damaged = [row for row in rows if row.get("phase") == "ON04-isolated-proof-tamper-and-restore"]
    require({x["changed"] for x in damaged if x["raw-log-identical"] and x["no-rerun"]} ==
            {"judgment_tc_sanity_0009.json", "triage_run.json"}, "isolated proof failures not observed")
    expected = {
        "0009": ("SMOKE_PASS", 24, 24, 0), "0010": ("FAIL", 24, 24, 0), "0011": ("UNCHECKED", 1, 1, 0),
        "0012": ("ERROR", 24, 24, 0), "0013": ("TIMEOUT", None, None, None),
        "0014": ("UNCHECKED", None, None, None), "0015": ("SMOKE_PASS", 27, 27, 0),
        "0016": ("UNCHECKED", 3, 2, 1), "0017": ("SMOKE_PASS", 24, 24, 0),
    }
    for seed, (status, required, checked, missed) in expected.items():
        name = "negative-strict" if int(seed) <= 14 else "disjoint-and-missed"
        proof = data(logs / f"{name}-{seed}-proof.json")
        raw = logs / f"{name}-{seed}-raw.log"
        require(proof["original_result"]["status"] == status and not proof["original_result"]["formal_pass"]
                and proof["raw_sha256"] == sha(raw), f"{seed}: wrong original receipt")
        found = [x for x in evidence if x["seed"] == seed and x["run"] == proof["expected_event_run"]]
        require(len(found) == 1 and found[0]["current"] == status, f"{seed}: different selected task")
        msg = found[0]["summary"]
        for tag, count in zip(("应检", "已检", "漏检"), (required, checked, missed)):
            value = str(count) if count is not None else "未知"
            require(re.search(rf"{tag}\s+{value}(?!\d)", msg), f"{seed}: incorrect {tag} in {msg}")
        if seed == "0017":
            require("result_o[12]" in found[0]["unverified"], "masked bit not visible")
        print(f"F3 {seed} {msg}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("summary", type=Path, help="ON04-01 or the original test bundle")
    parser.add_argument("table", type=Path, help="ON04-02/on04-f2-evidence or its original test directory")
    args = parser.parse_args()
    try:
        tests = actual_tests(args.summary / "results.xml")
        verify_examples(args.summary, tests["blueprint_early_ui"])
        verify_history(args.summary, tests["on03_gui_policy_contract"])
        verify_table(args.table)
    except (ValueError, OSError, KeyError, TypeError, ET.ParseError) as error:
        parser.exit(1, f"ON04 evidence mismatch: {error}\n")
