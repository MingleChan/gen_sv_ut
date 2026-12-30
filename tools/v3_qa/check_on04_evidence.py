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
            "on04_runtime_error", "on04_table_error", "on04_link_replacement", "on03_gui_policy_contract", "table_check_ui", "test_inventory_contract"}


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


def actions(folder):
    rows = [json.loads(x) for x in (folder / "actions.jsonl").read_text().splitlines()]
    require(rows and rows[-1]["action"] == "finished", f"{folder.name}: missing terminal action")
    for row in rows:
        if row["action"] == "actual-window":
            png = (folder / row["file"]).read_bytes()
            require(png.startswith(b"\x89PNG\r\n\x1a\n") and len(png) > 5000, row["file"])
    return rows


def no_checks(labels, execution, audit, qualification):
    for label, word in (("Execution", execution), ("Audit", audit), ("Qualification", qualification)):
        for prefix in ("on04Result", "trust"):
            require(word in labels[prefix + label], f"missing {prefix}{label}={word}")
    counts = labels["on04ResultCounts"]
    require(all(k + " 未知" in counts for k in ("应检", "已检", "漏检")), counts)


def verify_runtime(base):
    folder = base / "on04-runtime-evidence"
    rows = actions(folder)
    require(rows[-1] == {"action": "finished", "expected": 4, "matched": 4, "new-processes": False},
            "runtime faults: unexpected processes or missing rows")
    identities = set()
    for route in ("example", "quick"):
        for mode in ("exit23", "timeout"):
            name = f"{route}-{mode}"
            path = folder / name
            receipt = data(path / "receipt.json")
            child = data(path / "child.stdout.json")
            require(receipt["result"] == child and receipt["exit_code"] == 1, name + ": changed original")
            report = child.get("backend_result", child)
            j = report["judgment"]
            execution, status, code = ("TIMEOUT", "TIMEOUT", -1) if mode == "timeout" else ("FAILED", "ERROR", 23)
            require(report["compile_exit_code"] == 0 and report["run_exit_code"] == code and
                    j["execution"] == execution and j["audit"] == "INVALID" and j["status"] == status and
                    j["qualification"] == "LIMITED" and not j["formal_pass"] and not j["smoke_pass"] and
                    not report["audit"]["obligations"] and not report["audit"]["fields"], name)
            require(hashlib.sha256(report["log"].encode()).hexdigest() == report["log_sha256"],
                    name + ": child output digest")
            if route == "example":
                require(data(path / "result.json") == child, name + ": changed on disk")
                for file, digest in report["exported_evidence"].items():
                    require(sha(path / file) == digest, name + ": changed " + file)
            started, = [r for r in rows if r["action"] == "visible-launch" and r["record"] == name]
            shown, = [r for r in rows if r["action"] == "visible-history" and r["record"] == name]
            require(started["controlled-before-dut"] and started["actual-compile"] and started["cli-exit"] == 1
                    and shown["same-record"] and shown["id"] not in identities, name + ": missing GUI action")
            identities.add(shown["id"])
            no_checks(shown["labels"], execution, "INVALID", "LIMITED")
            print(f"{name} execution={execution} checked=unknown elapsed={started['elapsed-ms']}ms")


def verify_missing_table_tool(base):
    folder = base / "on04-table-error-evidence"
    rows = actions(folder)
    require(rows[-1] == {"action": "finished", "original-results-preserved": True,
                         "physical-simulations": 1, "records": 2}, "missing tool: incomplete run")
    good = data(folder / "success/result.json")
    error = data(folder / "missing/result.json")
    for name in ("success", "missing"):
        path = folder / name
        require((folder / f"{name}-child.stdout.json").read_bytes() == (path / "result.json").read_bytes() and
                sha(path / "result.json") == data(path / "receipt.json")["result_sha256"], name)
    successful = good["audit"]["obligations"][0]
    require(successful["checked"] == successful["required"] == 4 and good["judgment"]["smoke_pass"] and
            not good["judgment"]["formal_pass"], "wrong initial check")
    require(error["judgment"]["execution"] == "NOT_STARTED" and not error["judgment"]["formal_pass"] and
            not error["judgment"]["smoke_pass"], "missing compiler: execution promoted")
    selected = [row for row in rows if row["action"] == "selected-summary"]
    require(len(selected) == 3 and selected[0]["id"] == selected[2]["id"] != selected[1]["id"],
            "missing compiler: wrong history")
    for row, expected in zip(selected, (error, good, error)):
        require(data(folder / (row["stage"] + "-gui-original.json")) == expected, "changed GUI original")
        if expected is error:
            no_checks(row["labels"], "NOT_STARTED", "UNVERIFIED", "UNSUPPORTED")
    print("F2 compiler missing: one physical simulation, two records, current error retained")



def verify_link_replacement(base):
    folder = base / "on04-link-evidence"
    rows = [json.loads(line) for line in (folder / "actions.jsonl").read_text().splitlines()]
    prior, latest = [row for row in rows if row["action"] == "visible-quick-launch"]
    for i, (launch, receipt) in enumerate(((prior, "prior-success"), (latest, "latest-error"))):
        path = folder / (receipt + ".json")
        original = data(path)
        require(launch["id"].endswith(sha(path)) and launch["exit"] == original["exit_code"] == i
                and not original["result"]["judgment"]["formal_pass"], receipt)
    replaced, = [row for row in rows if row["action"] == "link-instead-of-newest"]
    require(replaced["selected"] == replaced["newest"] == latest["id"] and replaced["count"] == 2 and
            replaced["prior"] == prior["id"] and "未核验" in replaced["applicability"] and
            "未知" in replaced["execution"] and "PASS" not in replaced["summary"], "linked row promoted")
    restored = rows[-1]
    require(restored["action"] == "restored" and restored["originals-match"] and
            restored["selected"] == latest["id"] and "NOT_STARTED" in restored["execution"],
            "missing restoration of the latest record")
    print("F1 quick history: linked record remains selected and untrusted until restoration")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("summary", type=Path, help="ON04-01 or the original test bundle")
    parser.add_argument("table", type=Path, help="ON04-02/on04-f2-evidence or its original test directory")
    args = parser.parse_args()
    try:
        tests = actual_tests(args.summary / "results.xml")
        verify_examples(args.summary, tests["blueprint_early_ui"])
        verify_history(args.summary, tests["on03_gui_policy_contract"])
        verify_link_replacement(args.summary)
        verify_runtime(args.summary)
        verify_missing_table_tool(args.summary)
        verify_table(args.table)
    except (ValueError, OSError, KeyError, TypeError, ET.ParseError) as error:
        parser.exit(1, f"ON04 evidence mismatch: {error}\n")
