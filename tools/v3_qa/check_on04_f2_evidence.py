#!/usr/bin/env python3
"""Check actual ON04 F2 QtTest artifacts without loading Studio code."""

import argparse
import hashlib
import json
import re
import struct
from pathlib import Path


GOLDEN = [
    {"in_valid": "1", "a": "1", "b": "2", "result": "3"},
    {"in_valid": "1", "a": "4095", "b": "1", "result": "4095"},
    {"in_valid": "1", "a": "-4096", "b": "-1", "result": "-4096"},
    {"in_valid": "1", "a": "-3", "b": "2", "result": "-1"},
]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def document(path):
    return json.loads(path.read_bytes())


def unique(rows, action, case=None):
    found = [
        row for row in rows
        if row["action"] == action and (case is None or row.get("case") == case)
    ]
    require(len(found) == 1, f"{action} / {case}: expected one trace entry, found {len(found)}")
    return found[0]


def verify_run(folder, trace, name, fault=False, partial=False):
    actual = unique(trace, "run-visible-real-icarus", name)
    summary = unique(trace, "summary-and-hud-match-original", name)
    details = unique(trace, "open-read-only-original-result", name)
    run = folder / name
    receipt = document(run / "receipt.json")
    project = document(run / "project.json")
    saved = (run / "inputs.json").read_bytes()
    result = (run / "result.json").read_bytes()
    log = (run / "simulation.log").read_bytes()
    report = json.loads(result)
    table = json.loads(saved)
    judge = report["judgment"]
    audit = report["audit"]
    labels = summary["labels"]
    record = actual["record"]
    wanted_mask = "0fff" if partial else "1fff"
    expected_exit = int(fault)

    require(record == summary["record"] == details["record"], f"{name}: mixed record identity")
    require(record == f"table-{receipt['finished_ms']}-{digest((run / 'receipt.json').read_bytes())}",
            f"{name}: record ID does not bind to its receipt bytes")
    require(receipt["schema"] == "svut.studio.table.v1", f"{name}: wrong receipt schema")
    require(expected_exit == actual["exit"] == receipt["exit_code"] == report["run_exit_code"],
            f"{name}: wrong physical execution outcome")
    require(digest(saved) == receipt["table_sha256"] == report["table"]["sha256"],
            f"{name}: saved table does not match executed table")
    require(digest(result) == receipt["result_sha256"] == actual["same-process-stdout-sha256"],
            f"{name}: saved result does not match the same Qt child's stdout")
    require(digest(log) == report["log_sha256"] == actual["raw-log-sha256"],
            f"{name}: physical log digest differs")
    require(report["log"].encode() == log, f"{name}: physical log contents differ")
    require(receipt["ir_sha256"] == digest((run / "project.json").read_bytes()) == report["project"]["ir_sha256"],
            f"{name}: actual canonical engineering input differs")
    require(project["project_id"] == report["project"]["id"], f"{name}: project ID differs")
    require(project["dut"]["parameter_set_id"] == report["project"]["parameter_set_id"],
            f"{name}: parameter set differs")
    require(document(folder / f"{name}-gui-original.json") == report, f"{name}: different GUI raw result")
    require(table["rows"] == GOLDEN and table["latency"] == 2 and table["masks"] == {"result": f"0x{wanted_mask}"},
            f"{name}: saved table differs from independent F2 data")
    require(table["input_valid"] == "in_valid" and table["output_valid"] == "out_valid", f"{name}: wrong valid signals")
    require(report["backend"]["name"] == "icarus" and report["backend"]["version"] == "12.0" and
            report["backend"]["verified_executable"] and report["actual_level"] == "L1",
            f"{name}: absent real Icarus L1 tool evidence")
    require(judge["formal_pass"] is False and judge["smoke_pass"] is (not fault) and judge["qualification"] == "LIMITED",
            f"{name}: wrong qualification")
    require(judge["execution"] == ("FAILED" if fault else "SUCCESS") and
            judge["audit"] == audit["verdict"] == ("FAIL" if fault else "COMPLETE"),
            f"{name}: wrong execution or audit")
    require(judge["execution"] in labels["Execution"] and judge["execution"] in labels["trustExecution"] and
            judge["audit"] in labels["Audit"] and judge["audit"] in labels["trustAudit"] and
            judge["qualification"] in labels["Qualification"] and judge["qualification"] in labels["trustQualification"],
            f"{name}: visible verdict differs from raw verdict")
    require(record in labels["Identity"], f"{name}: wrong visible record ID")
    obligation = re.search(
        rb"\[SVUT_OBLIGATION_V1\] CH=quick BEAT=0 FIELD=result REQUIRED=(\d+) CHECKED=(\d+) "
        rb"MISSED=(\d+) UNKNOWN=(\d+) DIFF=(\d+) UNREACHED=0 WAIVED=0 MASK=([0-9a-f]+)",
        log,
    )
    require(obligation is not None and obligation.groups() ==
            (b"4", b"4", b"0", b"0", b"2" if fault else b"0", wanted_mask.encode()),
            f"{name}: physical log has wrong checks or mask")
    for label, count in {"应检": 4, "已检": 4, "漏检": 0, "未知": 0, "差异": 2 if fault else 0}.items():
        require(re.search(fr"{label}\s*[:：]?\s*{count}(?!\d)", labels["Counts"]),
                f"{name}: visible label {label} does not match physical log")
    if fault:
        require(b"TXN=2 CYCLE=3 FIELD=result EXP=0fff ACT=1000" in log, f"{name}: wrong physical first failure")
        first = audit["first_issue"]
        require((first["txn"], first["cycle"], first["field"], first["expected"], first["actual"]) ==
                ("2", "3", "result", "0fff", "1000"), f"{name}: wrong machine first failure")
    else:
        require(audit["first_issue"] is None, f"{name}: unexpected first failure")
    if partial:
        require(re.search(r"result[^\n]*\b12\b", labels["Unverified"]), f"{name}: bit 12 not identified")
    for artifact, expected in report["exported_evidence"].items():
        require(digest((run / artifact).read_bytes()) == expected, f"{name}: {artifact} digest differs")
    require(b"$enddefinitions" in (run / "quick.vcd").read_bytes(), f"{name}: no VCD definitions")
    return report["project"]["id"], record


def verify(folder):
    trace = [json.loads(line) for line in (folder / "actions.jsonl").read_text().splitlines()]
    normal = verify_run(folder, trace, "normal")
    wrap = verify_run(folder, trace, "wraparound", fault=True)
    restored = verify_run(folder, trace, "restored")
    partial = verify_run(folder, trace, "partial-mask", partial=True)
    require(normal[0] == restored[0] == partial[0] != wrap[0], "Projects are not isolated as expected")
    require(len({normal[1], restored[1], partial[1], wrap[1]}) == 4, "A run overwrote a previous identity")

    for name, reason in {"header": "头文件", "model": "模型", "scenario": "场景", "parameter": "参数"}.items():
        change = unique(trace, "change-test-owned-input", name)
        case = unique(trace, "stale-original-preserved", name)
        require(case["record"] == normal[1], f"{name}: original picked history changed")
        require(change["old-sha256"] == digest((folder / f"{name}-before.input").read_bytes()) and
                change["changed-sha256"] == digest((folder / f"{name}-changed.input").read_bytes()) and
                change["old-sha256"] != change["changed-sha256"], f"{name}: mutation not demonstrated")
        restored = unique(trace, "restored-input-verified", name)
        require(restored["record"] == normal[1] and "已检 4" in restored["labels"]["Counts"],
                f"{name}: original not re-audited after restoration")
        for field in ("Applicability", "trustApplicability"):
            require("未发现变化" in restored["labels"][field], f"{name}: restoration not verified")
            require(reason in case["labels"][field] and "过期" in case["labels"][field],
                    f"{name}: HUD and results page do not agree")
        require(document(folder / f"{name}-gui-original.json") == document(folder / "normal/result.json"),
                f"{name}: stale view changed the original machine-readable report")

    bad = unique(trace, "damaged-log-cannot-be-promoted")
    require(bad["record"] == normal[1] and
            bad["original-log-sha256"] == digest((folder / "normal/simulation.log").read_bytes()) and
            bad["damaged-log-sha256"] == digest((folder / "damaged-simulation.log").read_bytes()) and
            bad["original-log-sha256"] != bad["damaged-log-sha256"],
            "Damaged evidence is not tied to the real original")
    require("FULL" not in bad["labels"]["Qualification"] and "FULL" not in bad["labels"]["trustQualification"],
            "Damaged evidence promoted qualification")
    finish = unique(trace, "finished")
    require(finish["real-icarus-runs"] == 4 and finish["normal-project-records"] == 3 and
            finish["fault-project-records"] == 1 and finish["original-records-preserved"] is True,
            "Terminal trace does not preserve four separate records")

    pngs = [row for row in trace if row["action"] == "actual-window"]
    require(len(pngs) >= 24 and len({row["file"] for row in pngs}) == len(pngs), "Missing unique screenshot trail")
    for row in pngs:
        image = (folder / row["file"]).read_bytes()
        require(image.startswith(b"\x89PNG\r\n\x1a\n") and image[12:16] == b"IHDR" and len(image) > 5000,
                f"{row['file']}: invalid screenshot")
        require(struct.unpack(">II", image[16:24]) == (row["width"], row["height"]), f"{row['file']}: dimensions differ")
    print(f"ON04 F2 evidence verified: 4 real receipts, 4 stale inputs, 1 bad log, {len(pngs)} PNG")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("evidence", type=Path)
    arguments = parser.parse_args()
    try:
        verify(arguments.evidence)
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, f"ON04 F2 evidence verification failed: {error}\n")
