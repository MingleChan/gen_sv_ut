"""Check detached GP02 reports against the frozen F2 and E01 inputs, without running Studio."""
import hashlib
import json
from pathlib import Path
import xml.etree.ElementTree as ET


ROOT = Path(__file__).resolve().parents[2]
F2 = ROOT / "docs/delivery/v3/evidence/ON04/ON04-02/on04-f2-evidence"
COMPLETE = "declared field checks complete"
FAIL = "simulation or check failure"
CASES = {
    "quick": ("COMPLETE", "SMOKE_PASS", COMPLETE),
    "detached": ("COMPLETE", "SMOKE_PASS", COMPLETE),
    "manual": ("COMPLETE", "SMOKE_PASS", COMPLETE),
    "project": ("COMPLETE", "SMOKE_PASS", COMPLETE),
    "failure": ("FAIL", "FAIL", FAIL),
    "truncated": ("INVALID", "ERROR", "invalid, duplicate or contradictory evidence"),
    "mismatch": ("INVALID", "ERROR", "backend provenance log digest mismatch"),
    "corrupt": ("INVALID", "ERROR", "malformed backend provenance sidecar"),
    "forged": ("INVALID", "ERROR", "forged or unverified backend qualification claim"),
    "legacy": ("COMPLETE", "UNCHECKED", COMPLETE),
    "changed": ("COMPLETE", "UNCHECKED", COMPLETE),
    "literal": ("COMPLETE", "UNCHECKED", COMPLETE),
    "missed": ("INCOMPLETE", "UNCHECKED", "missing checks"),
    "sim_all_group": ("UNVERIFIED", "UNCHECKED", "unattributed multi-testcase evidence"),
    "tail": ("FAIL", "FAIL", FAIL),
    "timeout": ("FAIL", "TIMEOUT", FAIL),
}
BACKEND_CAUSES = {
    "truncated": ("MARKER_TRUNCATED", 4), "mismatch": ("PROVENANCE_DIGEST_MISMATCH", 0),
    "corrupt": ("PROVENANCE_INVALID", 0), "forged": ("PROVENANCE_FORGED", 0),
}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def canonical(value):
    # JSON distinguishes false, 0 and null. Ordinary Python equality does not.
    return json.dumps(value, sort_keys=True, ensure_ascii=False, allow_nan=False)


def unique_keys(pairs):
    obj = dict(pairs)
    require(len(obj) == len(pairs), "duplicate JSON field")
    return obj


def check_junit(raw, judged, issue):
    root = ET.fromstring(raw)
    failed = judged["audit"] != "COMPLETE"
    require(root.tag == "testsuite" and root.attrib == {
        "name": "svut.audit", "tests": "1", "failures": str(int(failed))}, "JUnit suite/count")
    require([el.tag for el in root] == ["properties", "testcase"], "JUnit structure")
    properties, testcase = root
    expected = {key: judged[key] for key in ("execution", "audit", "status", "qualification")}
    expected.update(qualification_request="LIMITED", qualification_basis="", staleness="CURRENT",
                    formal_pass="false", smoke_pass=str(judged["smoke_pass"]).lower())
    props = {el.get("name"): el.get("value") for el in properties}
    require(all(el.tag == "property" and set(el.attrib) == {"name", "value"} and not len(el) for el in properties)
            and len(properties) == len(expected)
            and props == expected, "JUnit judgment properties")
    require(testcase.attrib == {"name": "required_fields"} and len(testcase) == int(failed),
            "JUnit testcase/failure count")
    if failed:
        detail = f'{judged["audit"]} {judged["reason"]}'
        if issue:
            detail += (" {kind} {channel} #{txn} C{cycle} {field} EXP={expected} ACT={actual}").format(**issue)
        node = testcase[0]
        require(node.tag == "failure" and node.attrib == {"type": judged["audit"]} and not len(node) and node.text == detail,
                "JUnit failure reason or first issue")


def frozen_f2(name):
    path = F2 / name
    raw = (path / "simulation.log").read_bytes()
    sidecar = (path / "simulation.log.provenance.json").read_bytes()
    run = json.loads((path / "result.json").read_bytes())
    require(run["log"].encode() == raw and run["log_sha256"] == hashlib.sha256(raw).hexdigest()
            and json.loads(sidecar) == run["provenance"], "frozen F2 inputs disagree")
    log_rows = raw.splitlines()
    counts, = [line for line in log_rows if line.startswith(b"[SVUT_OBLIGATION_V1] ")]
    differences = 2 if name == "wraparound" else 0
    require(f"REQUIRED=4 CHECKED=4 MISSED=0 UNKNOWN=0 DIFF={differences}".encode() in counts,
            "frozen F2 compare counts")
    obligation, = run["audit"]["obligations"]
    require([obligation[k] for k in ("required", "checked", "missed", "unknown", "diff")] == [4, 4, 0, 0, differences],
            "frozen obligation differs from raw comparisons")
    if name == "wraparound":
        first, second = [line for line in log_rows if line.startswith(b"[SVUT_ISSUE_V1] ")]
        require(b"KIND=DIFF CH=quick TXN=2 CYCLE=3 FIELD=result EXP=0fff ACT=1000" in first
                and b"TXN=3 CYCLE=4 FIELD=result EXP=1000 ACT=0fff" in second
                and run["audit"]["first_issue"] == dict(kind="DIFF", channel="quick", txn="2", cycle="3",
                                                         field="result", expected="0fff", actual="1000"),
                "frozen first issue differs from raw transactions")
    return raw, sidecar, run


def legacy_inputs():
    fixture = json.loads((ROOT / "native/tests/e01/legacy-audit-fixtures.json").read_bytes())
    rows = {i: ("\n".join(fixture[i][1]) + "\n").encode() for i in (0, 2, 5)}
    return {"legacy": rows[0], "changed": rows[0], "sim_all_group": rows[0], "missed": rows[2],
            "literal": b"touch \"$GP02_MARKER\"\n<a href='file:///'>open</a>\n" + rows[0],
            "tail": b"comment\n" * 9000 + rows[5], "timeout": b"[TIMEOUT] watchdog\n"}


def check_sidecar(directory, case, source):
    sides = list(directory.glob("*.provenance.json")) + list(directory.glob("manual.json"))
    require(len(sides) == int(source is not None), "missing or unexpected sidecar")
    if source is None:
        return
    name = "manual.json" if case in ("manual", "mismatch") else "input.log.provenance.json"
    require(sides[0].name == name, "wrong sidecar selection")
    saved = sides[0].read_bytes()
    if case == "forged":
        expected = dict(json.loads(source), qualification="FULL")
        require(canonical(json.loads(saved)) == canonical(expected), "wrong provenance claim fixture")
    else:
        require(saved == source, "different sidecar bytes")


def fields_from_log(raw):
    result = []
    for line in raw.splitlines():
        if line.startswith(b"[SVUT_FIELD_V1] "):
            row = dict(item.split("=", 1) for item in line.decode().split()[1:])
            counts = {key.lower(): int(row[key]) for key in ("REQUIRED", "CHECKED", "MISSED", "UNKNOWN", "DIFF")}
            result.append(dict(counts, channel=row["CH"], field=row["FIELD"]))
    return result


def expected_report(case, raw, frozen, legacy):
    audit, status, reason = CASES[case]
    # The original F2 run binds its actual first issue and all four comparisons to the saved log.
    expected = dict(frozen["audit"], verdict=audit, reason=reason)
    if legacy:
        expected.pop("backend_scope")
        expected["obligations"] = []
        expected["fields"] = fields_from_log(raw)
    if case == "truncated":
        expected.pop("backend_scope")
    causes = []
    if case == "failure":
        causes = frozen["judgment"]["failure_sources"]
    elif case in BACKEND_CAUSES:
        kind, line = BACKEND_CAUSES[case]
        causes = [dict(source="BACKEND", kind=kind, line=line, count=1)]
    elif case == "timeout":
        causes = [dict(source="SCB", kind="FAIL", line=1, count=1)]
    elif case == "tail":
        line = next(i for i, s in enumerate(raw.splitlines(), 1) if b"DIFF=1" in s)
        causes = [dict(source="SCB", kind="DIFF", line=line, count=1)]
    # Detached execution defaults to SUCCESS even for the archived failed Icarus process.
    expected["judgment"] = dict(execution="TIMEOUT" if case == "timeout" else "SUCCESS", audit=audit, status=status,
                                qualification="LIMITED", formal_pass=False, smoke_pass=status == "SMOKE_PASS",
                                reason=reason, failure_sources=causes, first_cause=causes[0] if causes else None,
                                staleness={"state": "CURRENT", "reasons": []})
    return expected


def paired_export(directory, suffix):
    saved = (directory / ("studio." + suffix)).read_bytes()
    require(saved == (directory / ("cli." + suffix)).read_bytes(), "GUI/CLI export bytes differ")
    return saved


def check_exports(folder: Path):
    """Validate complete JSON and JUnit reports for every GP02 sample against its own inputs."""
    case = "frozen sources"
    try:
        normal, normal_side, normal_run = frozen_f2("normal")
        fault, fault_side, fault_run = frozen_f2("wraparound")
        legacy = legacy_inputs()
        logs = dict(legacy, failure=fault, truncated=normal.split(b"\n", 1)[1])
        sides = {"quick": normal_side, "manual": normal_side, "project": normal_side, "forged": normal_side,
                 "failure": fault_side, "mismatch": fault_side, "corrupt": b"{invalid"}
        for case in CASES:
            directory = folder / case
            raw = (directory / "input.log").read_bytes()
            require(raw == logs.get(case, normal), "different source log")
            check_sidecar(directory, case, sides.get(case))
            expected = expected_report(case, raw, fault_run if case == "failure" else normal_run, case in legacy)
            actual = json.loads(paired_export(directory, "json"), object_pairs_hook=unique_keys)
            require(isinstance(actual, dict) and set(actual) == set(expected), "JSON report fields")
            for key, value in expected.items():
                require(canonical(actual[key]) == canonical(value), "incorrect JSON " + key)
            check_junit(paired_export(directory, "xml"), expected["judgment"], expected["first_issue"])
    except (OSError, ValueError, KeyError, TypeError, StopIteration, ET.ParseError) as exc:
        raise ValueError(f"GP02 {case}: {exc}") from exc
