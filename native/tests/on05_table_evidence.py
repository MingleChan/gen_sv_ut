"""Re-read saved F2 artifacts after the launch directory and GUI are gone.

Usage: python3 native/tests/on05_table_evidence.py PATH_TO_SVUT_ON05_TABLE_EVIDENCE
"""
from hashlib import sha256
import json
from pathlib import Path
from statistics import median
import sys


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def load(path):
    return json.loads(path.read_bytes())


def verify_waveform(path, events):
    """Independent, fixture-specific VCD check at the real E03 timestamps."""
    lines = path.read_text().splitlines()
    assert lines[lines.index("$timescale") + 1].strip() == "1ps"
    target = next(line.split()[3] for line in lines if " q_result " in line)
    changes = []
    tick = 0
    for line in lines:
        if line.startswith("#"):
            tick = int(line[1:]) * 1000
        if line.startswith("b") and line.endswith(" " + target):
            changes.append((tick, line.split()[0][1:].zfill(13)))
    for event in events:
        fs = int(event["sim_time_fs"])
        assert [value for t, value in changes if t <= fs][-1] == event["actual"]


def inspect(folder):
    trace = [json.loads(s) for s in (folder / "actions.jsonl").read_text().splitlines()]
    by_action = lambda key: [e for e in trace if e["action"] == key]
    env, = by_action("environment")
    assert env["monotonic"] and [e["clicks"] for e in by_action("selected")] == [1, 1]
    assert all("事务 2" in e["issue"] and "4095" in e["issue"] and "-4096" in e["issue"]
               and "a=4095" in e["input"] and "b=1" in e["input"] for e in by_action("selected"))
    switched, = by_action("transaction-3")
    assert "事务 3" in switched["issue"] and "66000000 fs" in switched["cursor"]
    assert "真实 VCD" in switched["source"]
    assert {e["case"]: e["review"] for e in by_action("refused")} == {
        "macro": True, "input": False, "interface": True}
    assert by_action("cancelled")[0]["count"] == 2
    assert by_action("deadline")[0]["elapsed-ns"] >= 25_000_000_000
    assert all((folder / e["file"]).read_bytes().startswith(b"\x89PNG") for e in by_action("actual-window"))
    assert by_action("actual-window")[-1]["file"] == "review.png"
    warm_and_samples = ["warm", *(f"run-{i}" for i in range(1, 11))]
    all_runs = ["parent", "replay", "timeout", *warm_and_samples]
    records = by_action("record")
    assert [r["case"] for r in records] == all_runs and len({r["id"] for r in records}) == len(records)
    parent = records[0]
    origin = load(folder / "parent/project.json")
    mixed, = by_action("mixed-generation")
    changed = load(folder / "changed-project.json")
    result_width = lambda project: next(row["width"]["bits"] for row in project["ports"] if row["name"] == "result")
    assert mixed["held"] == parent["id"] and "接口" in mixed["reason"] and mixed["records"] == 2
    assert result_width(origin) == mixed["recorded"] == 13 and result_width(changed) == mixed["new"] == 14
    assert digest(folder / "changed-state.json") == mixed["state"]
    assert digest(folder / "changed-interface.sv") in [s["sha256"] for s in changed["sources"] if s["kind"] == "rtl"]
    altered, = by_action("parent-changed")
    restored, = by_action("parent-restored")
    assert altered["parent"] == restored["parent"] == parent["id"]
    assert altered["child"] == restored["child"] == records[-1]["id"]
    assert altered["changed"] != altered["original"] == restored["restored"] == digest(folder / "parent/simulation.log")
    assert "未核验" in altered["reason"]
    latest = folder / all_runs[-1] / "result.json"
    assert altered["child-original"] == digest(latest) and "待核对" in altered["counts"]
    assert load(folder / "child-with-changed-parent.json") == load(latest)
    both, = by_action("child-also-changed")
    assert both["id"] == altered["child"] and "未核验" in both["reason"]
    assert both["changed"] == sha256(latest.read_bytes() + b" ").hexdigest()
    archive, = by_action("archive-only")
    assert archive["depth"] == 2 and archive["legacy"] and not archive["legacy-link"]
    rejected = by_action("relation-rejected")
    assert len(rejected) == 6 and all("未核验" in row["reason"] for row in rejected)
    assert {row["case"] for row in rejected} == {
        "different-project", "not-failed", "changed-exact", "same-run", "wrong-base", "wrong-difference"}
    golden = load(folder / "parent/inputs.json")
    assert golden["latency"] == 2 and golden["masks"] == {"result": "0x1fff"}
    assert golden["rows"] == [dict(in_valid="1", a=str(a), b=str(b), result=str(exp))
                              for a, b, exp in [(1, 2, 3), (4095, 1, 4095), (-4096, -1, -4096), (-3, 2, -1)]]
    original = folder / "sat_add13.original.sv"
    editor, = by_action("editor-repair")
    assert editor["save"] == "Ctrl+S" and "已保存" in editor["status"]
    assert Path(editor["file"]).name == "sat_add13.sv"
    assert editor["before"] == digest(original) and editor["after"] == digest(folder / "warm/sat_add13.sv")
    assert editor["before"] != editor["after"]
    assert {"editor-before.png", "editor-pending.png", "editor-saved.png"}.issubset(
        {e["file"] for e in by_action("actual-window")})
    target_line = editor["line"] - 1
    assert "ON04_SATURATE_(sum)" in original.read_text().splitlines()[target_line]
    assert "sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum" in (
        folder / "warm/sat_add13.sv").read_text().splitlines()[target_line]
    event_runs = set()
    facts = []
    for record in records:
        name = record["case"]
        root = folder / name
        manifest = load(root / "receipt.json")
        assert manifest == record["manifest"] and record["id"].endswith(digest(root / "receipt.json"))
        assert digest(root / "result.json") == manifest["result_sha256"]
        assert digest(root / "inputs.json") == manifest["table_sha256"] == parent["manifest"]["table_sha256"]
        assert digest(root / "project.json") == manifest["ir_sha256"]
        assert manifest["project_key"] == parent["manifest"]["project_key"]
        report = load(root / "result.json")
        project = load(root / "project.json")
        assert project["project_id"] == origin["project_id"] == report["project"]["id"]
        assert report["project"]["ir_sha256"] == manifest["ir_sha256"]
        assert report["project"]["compile_identity"] == project["dut"]["compile_identity"]
        assert report["table"]["sha256"] == manifest["table_sha256"] and report["table"]["seed"] == "1"
        assert report["compile_exit_code"] == 0 and report["backend"]["verified_executable"]
        assert report["backend"]["name"] == "icarus" and report["backend"]["version"] == "12.0"
        for filename, sha in report["exported_evidence"].items():
            assert filename in {"simulation.log", "simulation.log.provenance.json", "quick.vcd", "golden-light.sv"}
            assert digest(root / filename) == sha
        assert load(root / "simulation.log.provenance.json") == report["provenance"]
        assert digest(root / "simulation.log") == report["log_sha256"] == report["provenance"]["log_sha256"]
        assert digest(root / "golden-light.sv") == report["generated_harness_sha256"]
        assert report["log"] == (root / "simulation.log").read_text()
        if name not in {"parent", "timeout"}:
            assert digest(root / "child.stdout.json") == manifest["result_sha256"]
        normal = name in warm_and_samples
        source = root / "sat_add13.sv" if normal else folder / "stalled.sv" if name == "timeout" else original
        actual_rtl, = [s for s in report["compiled_sources"] if s["path"].endswith("/sat_add13.sv")]
        assert digest(source) == actual_rtl["sha256"] and actual_rtl["path"] == editor["file"]
        if name != "parent":
            retest = manifest["retest"]
            assert manifest["parent_id"] == parent["id"]
            assert retest["base_ir_sha256"] == parent["manifest"]["ir_sha256"]
            assert retest["seed"] == "1" and retest["mode"] == ("exact" if name == "replay" else "current")
            if name == "replay":
                assert not retest["changes"] and project == origin
            else:
                change, = retest["changes"]
                assert change["path"] == actual_rtl["path"] and change["kind"] == "rtl"
                assert change["from"] == digest(original) and change["to"] == digest(source)
                changed, = [s for s in project["sources"] if s["kind"] == "rtl"]
                assert changed["sha256"] == digest(source)
                changed["sha256"] = digest(original)
                project["dut"]["compile_identity"] = origin["dut"]["compile_identity"]
                assert project == origin
        judgment = report["judgment"]
        assert not judgment["formal_pass"] and judgment["qualification"] == "LIMITED"
        assert judgment["smoke_pass"] == normal and manifest["exit_code"] == int(not normal)
        facts.append(dict(name=name, id=record["id"], result=judgment["status"],
                          rtl_sha256=digest(source), log_sha256=report["log_sha256"]))
        if name == "timeout":
            assert judgment["execution"] == "TIMEOUT" and report["run_exit_code"] == -1
            assert judgment["audit"] == "INVALID" and not report["table"]["seed_observed"]
            continue
        assert report["table"]["seed_observed"] and report["actual_level"] == "L1"
        identity = report["event_identity"]
        run = identity["run_id"]
        assert run not in event_runs and identity["task_id"] == "table_1"
        event_runs.add(run)
        assert f"[SVUT_TABLE_V1] SEED=1 RUN={run}\n" in report["log"]
        events = [json.loads(line.split(" ", 1)[1]) for line in report["log"].splitlines()
                  if line.startswith("[SVUT_EVENT_V2] ")]
        assert len(events) == 12 and all(e["run_id"] == run and e["task_id"] == "table_1" for e in events)
        checks = [e for e in events if e["event"] == "COMPARE"]
        assert [(e["input_seq"], e["tick"], e["field"]) for e in checks] == [(i, i + 1, "result") for i in range(1, 5)]
        assert [int(e["sim_time_fs"]) for e in checks] == [46_000_000, 56_000_000, 66_000_000, 76_000_000]
        assert [int(e["expected"], 2) for e in checks] == [3, 4095, 4096, 8191]
        assert [int(e["actual"], 2) for e in checks] == ([3, 4095, 4096, 8191] if normal else [3, 4096, 4095, 8191])
        verify_waveform(root / "quick.vcd", checks)
        obligation, = report["audit"]["obligations"]
        assert obligation["required"] == obligation["checked"] == 4
        assert obligation["unknown"] == obligation["missed"] == 0 and obligation["diff"] == (0 if normal else 2)
        if not normal:
            assert report["audit"]["first_issue"] == dict(actual="1000", expected="0fff", kind="DIFF",
                                                            channel="quick", cycle="3", txn="2", field="result")
    lineage, = by_action("lineage")
    assert lineage["child"] == records[-1]["id"] and lineage["parent"] == parent["id"]
    assert parent["id"] in lineage["visible"]
    saves = by_action("stable-save")
    refreshes = [e for e in by_action("refresh") if e["sample"] >= 0]
    assert [r["name"] for r in saves] == [r["name"] for r in refreshes] == warm_and_samples
    for i, (save, refresh) in enumerate(zip(saves, refreshes)):
        assert save["sample"] == refresh["sample"] == i
        assert save["elapsed-ns"] == refresh["save-sense-ns"]
        assert save["digest"] == digest(folder / save["name"] / "sat_add13.sv")
        assert save["digest"][:10] in save["notice"]
        assert refresh["starts"] == 1 and refresh["refreshed"] and "应检 4，已检 4" in refresh["result"]
    timing = {}
    for key, kind, bound in [("save-sense-ns", "save", 10**9), ("launch-refresh-ns", "refresh", 10**10)]:
        values = [item[key] for item in refreshes[1:]]
        machine, = [item for item in by_action("timing") if item["kind"] == kind]
        assert machine["median-ns"] == int(median(values)) and machine["max-ns"] == max(values)
        assert all(0 < t <= bound for t in values)
        timing[key] = dict(raw=values, median=median(values), slowest=max(values))
    return {"environment": env, "measurements": timing, "runs": facts}


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("Run without -O so evidence assertions are active")
    print(json.dumps(inspect(Path(sys.argv[1])), ensure_ascii=False, indent=2))
