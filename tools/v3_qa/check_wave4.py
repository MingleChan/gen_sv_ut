#!/usr/bin/env python3
"""Validate the saved GUI actions, packages and data independently of the application."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
from statistics import median
import subprocess
import sys
import xml.etree.ElementTree as ET
from zipfile import ZipFile

from wave4_gp02_checks import check_exports

ROOT = Path(__file__).resolve().parents[2]


def require(ok, detail):
    if not ok:
        raise ValueError(detail)


def data(path):
    return json.loads(path.read_bytes())


def sha(raw):
    return hashlib.sha256(raw).hexdigest()


def trace(directory):
    rows = [json.loads(line) for line in (directory / "actions.jsonl").read_text().splitlines()]
    def at(key):
        return [r for r in rows if r["action"] == key]
    for r in at("actual-window"):
        blob = (directory / r["file"]).read_bytes()
        require(blob.startswith(b"\x89PNG\r\n\x1a\n") and len(blob) > 200 and
                int.from_bytes(blob[16:20], "big") == r["width"] and
                int.from_bytes(blob[20:24], "big") == r["height"], f"bad screenshot: {r}")
    return at


def check_wave_replays(folder):
    """Reopening the other project must not redirect retests to the newest failure."""
    more = folder / "replays"
    at = trace(more)
    end, = at("finished")
    require(end["retained-B"] == 6 and len(at("replayed")) == 4 and len(at("actual-window")) == 4,
            "missing reopened-project tests")
    expected = []
    for mode in ("none", "large"):
        root = folder / ("B-" + mode)
        parent = data(root / "history.json")
        wave = ""
        if mode == "large":
            path, = root.glob("wave.vcd*")
            wave = sha(gzip.open(path).read() if path.suffix == ".gz" else path.read_bytes())
        for variant in ("exact", "fixed"):
            label = mode + "-" + variant
            h = data(more / label / "history.json")
            record, = [x for x in at("replayed") if x["scenario"] == label]
            require(record["parent"] == h["parentRun"] == parent["runId"] and record["run"] == h["runId"]
                    and parent["seed"] == record["seed"] == h["seed"]
                    and record["parent-sha"] == sha((root / "history.json").read_bytes())
                    and record["parent-log-sha"] == sha((root / "raw.log").read_bytes())
                    and record["parent-wave-sha"] == wave, "incorrect or overwritten replay parent")
            expected.append(f'sim 3 tc_sanity {h["seed"]} 50 {h["runId"]} {mode}')
    lines = (more / "trace.txt").read_text().splitlines()
    require([s for s in lines if s.startswith("sim ")] == expected, "extra or missing B launches")


def check_f4(folder):
    at = trace(folder)
    end, = at("finished")
    require(end["total-A"] == 15 and end["total-B"] == 2, "incomplete F4 sequence")
    original = data(folder / "A/history.json")
    identity = original["runId"]
    original_source = (folder / "A/dut.sv").read_bytes()
    fixed = original_source.replace(b" + (din == 37)", b"")
    edit, = at("editor-repair")
    require(fixed != original_source and edit["before"] == sha(original_source) and edit["after"] == sha(fixed)
            and (folder / "warm/dut.sv").read_bytes() == fixed and edit["save"] == "Ctrl+S" and
            Path(edit["file"]).name == "increment.sv", "editor did not save the actual repair")
    rejected, = at("macro-rejected")
    require("宏" in rejected["reason"] and "已阻止" in rejected["reason"] and rejected["launches"] == 1, "macro drift")
    hot, = at("macro-hot-rejected")
    exact, = at("interface-exact-rejected")
    review, = at("interface-review")
    digest = sha((folder / "A/history.json").read_bytes())
    require(hot["parent"] == exact["parent"] == identity and "不属于热复测" in hot["message"]
            and "源码" in exact["message"] and "I04" in review["status"] and review["unchanged"] == digest,
            "bad macro or interface retest guard")
    impact = data(folder / "interface/impact.json")
    change, = [c for c in impact["changes"] if c["name"] == "dout"]
    require(impact["interface_changed"] and change["old"]["width"] == 16 and change["new"]["width"] == 17
            and len(at("interface-review")) == 1, "missing interface review")
    mixed, = at("mixed-interface")
    other = data(folder / "interface/alternate.json")
    mismatch = data(folder / "interface/mixed-impact.json")
    def dout_width(project):
        port, = [p for p in project["ports"] if p["name"] == "dout"]
        return port["width"]["bits"]
    require(mixed["parent"] == identity and "冻结声明" in mixed["status"]
            and mixed["state"] == sha((folder / "interface/alternate-state.json").read_bytes())
            and mismatch["reviewed_ir_mismatch"] is True and mismatch["interface_changed"] is True
            and dout_width(data(folder / "A/project.json")) == 16 and dout_width(other) == 17
            and sha((folder / "interface/changed.sv").read_bytes()) in
            [s["sha256"] for s in other["sources"] if s["kind"] == "rtl"], "mixed-generation F4 state")
    require(len(at("summary-to-first")) == len(at("micro-wave")) == 3 and len(at("select-original-field")) == 6,
            "missing navigation trace")
    for label, mode in (("A", "small"), ("B-none", "none"), ("B-large", "large")):
        run = data(folder / label / "history.json")["runId"]
        landing, = [a for a in at("summary-to-first") if a["event"]["run_id"] == run]
        event = landing["event"]
        require(landing["navigation"] == 1 and 0 < landing["elapsed-ns"] < 30*10**9 and
                (event["event_seq"], event["field"], event["input_seq"], event["tick"]) == (114, "dout", 37, 38),
                "not the original first error")
        wave, = [a for a in at("micro-wave") if a["run"] == run]
        require(wave["first"] == 6 and wave["last"] == 70 and wave["mode"] == mode and
                wave["level"] == ("waveform" if mode == "small" else "samples"), "incorrect window or provenance")
        require(mode != "large" or ("16 MiB" in wave["reason"] and "外部" in wave["reason"]), "oversize note")
        require(mode != "none" or "缺失" in wave["reason"], "missing waveform note")
        status, = [a["status"] for a in at("summary-wave") if a["run"] == run and a["mode"] == mode]
        require(("波形未采集" in status) if mode == "none" else
                ("VCD" in status and "核验" in status and "波形未采集" not in status and
                 ("微波形" if mode == "small" else "外部") in status), "misleading VCD status")
        picked = [a["event"] for a in at("select-original-field") if a["event"]["run_id"] == run]
        raw = [json.loads(line.split(" ", 1)[1]) for line in (folder / label / "raw.log").read_text().splitlines()
               if line.startswith("[SVUT_EVENT_V2] ")]
        require(event == raw[113] and picked == [raw[111], raw[113]], "physical input and output selection")
    check_wave_replays(folder)
    child = at("child")
    require(len(child) == 14 and {e["parent"] for e in child} == {identity}, "detached retest")
    require([e["kind"] for e in child] == ["exact", "warm", *[f"run-{i}" for i in range(1, 11)],
                                         "watchdog", "cancel"], "missing child")
    for e in child:
        h = data(folder / e["kind"] / "history.json")
        pair, = h["pairs"]
        require(e["unchanged"] == digest and all(e[key] == h[field] for key, field in
                (("run", "runId"), ("parent", "parentRun"), ("seed", "seed"), ("case", "testcase"),
                 ("mode", "retryMode"), ("diff", "retryDifference"), ("outcome", "state"),
                 ("count", "transactions"))) and e["state"] == pair["status"] and
                e["process"] == ("stopped" if e["kind"] == "cancel" else "success"), "unbound child record")
    retained = at("retained")
    require(len(retained) == 2 and {r["negative"] for r in retained} == {"watchdog", "cancel"}, "missing stop cases")
    for key, name in (("history", "history.json"), ("wave", "wave.vcd"), ("raw", "raw.log")):
        require(all(r[key] == sha((folder / "A" / name).read_bytes()) for r in retained), f"altered original {name}")
    summary = {}
    for key, label, limit in [("stable-save", "save", 10**9), ("refresh", "refresh", 10**10)]:
        samples = at(key)
        require([r["index"] for r in samples] == list(range(11)), f"{key} samples")
        values = [r["ns"] for r in samples[1:]]
        recorded, = [x for x in at("timing") if x["kind"] == label]
        require(all(0 < n <= limit for n in values) and recorded["median-ns"] == int(median(values)) and
                recorded["max-ns"] == max(values), f"{key} performance budget")
        if label == "save":
            for i, row in enumerate(samples):
                name = f"run-{i}" if i else "warm"
                require(row["input"] == sha((folder / name / "dut.sv").read_bytes()), f"{name} input binding")
        else:
            require(all(row["parent"] == identity and "LIMITED" in row["after"] and "COMPLETE" in row["after"]
                        for row in samples), "refresh does not show this parent and independent diagnostic outcome")
        summary[label] = {"median_ns": median(values), "max_ns": max(values), "values_ns": values}
    return summary


def check_gp01(folder):
    at = trace(folder)
    original, = at("physical-f4-failure")
    source = folder / "producer"
    require(sha((source / "simulation.log").read_bytes()) == original["log-sha256"] and
            (original["expected"], original["physical-actual"]) == (38, 39) and
            data(source / "history.json")["runId"] == original["run"], "missing handoff origin")
    require(data(source / "judgment.json")["original_result"]["audit"] == "FAIL", "not an actual failed delivery")
    scopes = dict(diagnostic="DIAGNOSTIC_ONLY", reproduction="NEEDS_EXTERNAL", full="SELF_CONTAINED_INPUTS")
    original_files = {}
    times = {}
    for grade, scope in scopes.items():
        archive = folder / (grade + ".zip")
        action, = [r for r in at("visible-local-export") if r["grade"] == grade]
        unpack, = [r for r in at("extract") if r["grade"] == grade]
        require(action["sha256"] == sha(archive.read_bytes()) and 0 < action["since-result-ns"] <= 120*10**9 and
                unpack["elapsed-ns"] > 0, "archive identity or timing")
        with ZipFile(archive) as files:
            manifest_raw = files.read("manifest.json")
            require(manifest_raw == (folder / (grade + "-manifest.json")).read_bytes(), "different handoff manifest")
            manifest = json.loads(manifest_raw)
            require(manifest["grade"] == grade and manifest["self_containment"] == scope and
                    manifest["historical"]["run_id"] == original["run"] and
                    json.loads(files.read("diagnostic/history.json")) == manifest["historical"], "wrong handoff grade")
            entries = {e["path"] for e in manifest["files"]}
            require(len(entries) == len(manifest["files"]) == len(files.namelist()) - 1 and
                    entries | {"manifest.json"} == set(files.namelist()), "ambiguous archive inventory")
            inventory = data(folder / (grade + "-source-inventory.json"))
            for entry in manifest["files"]:
                raw = files.read(entry["path"])
                require(len(raw) == entry["bytes"] and sha(raw) == entry["sha256"] ==
                        inventory[entry["path"]].split(":")[0], "handoff bytes differ")
            original_files[grade] = {name: files.read(name) for name in files.namelist()}
        times[grade] = {"export_ns": action["since-result-ns"], "extract_ns": unpack["elapsed-ns"]}
    bad_metadata = set("""
        no-replay-qualification no-blockers no-replay malformed-blockers diagnostic-replay-claim
        reproduction-replay-claim non-contained-full-replay-claim self-contained-with-blockers
        wrong-native-replay-directory
    """.split())
    altered = {"changed-byte", "missing-attachment", "missing-manifest", "extra-command"}
    expected = set(scopes) | {"full-from-results"} | altered | bad_metadata
    actions = at("receiver-visible-fields-match-cli")
    require(set(r["case"] for r in actions) == expected and len(actions) == len(expected), "missing verification cases")
    for event in actions:
        sample = event["case"]
        accepted = sample in scopes or sample == "full-from-results"
        report = data(folder / (sample + "-cli.json"))
        require(data(folder / (sample + "-gui.json")) == report and event["unchanged-after-cli"] and
                0 < event["picker-to-fields-ns"] <= 60 * 10**9, "receiver field parity or timing")
        wanted = "VERIFIED" if accepted else ("INCOMPLETE" if sample == "missing-attachment" else "INVALID")
        replay = "INPUTS_VERIFIED_TOOL_REQUIRED" if sample in ("full", "full-from-results") else "BLOCKED"
        require(report["integrity"] == wanted and report["replay_qualification"] == replay and
                (accepted or "replay" not in report), f"{sample}: inaccurate replay status")
        require(wanted in event["labels"]["integrity"] and replay in event["labels"]["replay"], sample)
        if accepted:
            h = report["historical"]
            require(h["judgment"]["audit"] == "FAIL" and h["run_id"] == original["run"] and
                    not h["judgment"]["formal_pass"] and h["raw_evidence_verified"], "promoted original judgment")
        if sample in scopes:
            times[sample]["receiver_ns"] = event["picker-to-fields-ns"]
        if sample in bad_metadata:
            invalid = (folder / "metadata" / (sample + ".json")).read_bytes()
            m = json.loads(invalid)
            inventory = data(folder / (sample + "-source-inventory.json"))
            require(sha(invalid) == inventory["manifest.json"].split(":")[0], "missing negative manifest")
            saved = m.pop("manifest_sha256")
            require(saved == sha(json.dumps(m, ensure_ascii=False, sort_keys=True, separators=(",", ":")).encode()),
                    f"{sample} did not reach metadata validation")
    before = original_files["full"]["diagnostic/redacted-log.ndjson"]
    after = (folder / "changed-byte.ndjson").read_bytes()
    require(len(before) == len(after) and sum(a != b for a, b in zip(before, after)) == 1, "bad one-byte fixture")
    stale, = at("changed-authority-environment-rejects-prior-approval")
    cancel, = at("actual-directory-picker-cancel")
    menu, = at("visible-file-menu-without-project")
    again, = at("result-tools-open-receiver")
    finished, = at("finished")
    require(not stale["zip-created"] and stale["new-approval-required"] and cancel["existing-result-unchanged"]
            and cancel["candidate-directory-unchanged"] and menu["actual-verify-entry"] and again["same-action"]
            and finished["no-recipient-tool-or-transfer-command"] and finished["source-project-and-history-unchanged"],
            "handoff approval, identity, cancellation or read-only guard")
    return {"comparisons": len(actions), "timings": times,
            "compact": check_compact(folder / "compact", data(folder / "full-cli.json"))}


def check_compact(directory, expected):
    at = trace(directory)
    stages = at("compact-window")
    require([row["stage"] for row in stages] == ["empty", "verified", "expanded"], "missing compact frame")
    for row in stages:
        require((row["screen-width"], row["screen-height"]) == (800, 560)
                and 0 <= row["left"] < row["close-x"] < row["left"] + row["width"] <= 800
                and 0 <= row["top"] < row["close-y"] < row["top"] + row["height"] <= 560,
                f"cannot close compact receiver in {row['stage']}")
    menu, = at("visible-file-menu-without-project")
    end, = at("compact-receiver")
    require(menu["actual-verify-entry"] and end["closed"] and end["unchanged"] and end["copied-path"]
            and end["characters"] > 240 and end["copied-report"] == sha((directory / "copied.json").read_bytes())
            and data(directory / "copied.json") == expected, "incomplete read-only keyboard copy or mismatched report")
    return {"platform": stages[0]["platform"], "states": len(stages), "characters": end["characters"]}


def check_gp02(folder):
    check_exports(folder)
    at = trace(folder)
    samples = {
        "legacy": "UNCHECKED", "quick": "SMOKE_PASS", "detached": "SMOKE_PASS",
        "manual": "SMOKE_PASS", "failure": "FAIL", "missed": "UNCHECKED", "timeout": "TIMEOUT",
        "truncated": "ERROR", "mismatch": "ERROR", "corrupt": "ERROR", "forged": "ERROR",
        "sim_all_group": "UNCHECKED", "changed": "UNCHECKED", "tail": "FAIL", "literal": "UNCHECKED",
        "project": "SMOKE_PASS",
    }
    events, exports = at("audit"), at("compare-export")
    require(len(events) == len(samples) and {e["sample"] for e in events} == set(samples)
            and len(exports) == 2 * len(samples), "incomplete external audit")
    for event in events:
        name = event["sample"]
        base = folder / name
        require(event["log_sha256"] == sha((base / "input.log").read_bytes()), name + " original log")
        sidecar = b""
        if name in ("manual", "mismatch"):
            sidecar = (base / "manual.json").read_bytes()
        elif name in ("quick", "failure", "corrupt", "forged", "project"):
            sidecar = (base / "input.log.provenance.json").read_bytes()
        require(event["sidecar_sha256"] == sha(sidecar), name + " sidecar digest")
        for ext in (".json", ".xml"):
            fact, = [r for r in exports if r["sample"] == name and r["type"] == ext]
            blob = (base / ("studio" + ext)).read_bytes()
            require(sha(blob) == fact["sha256"] and (base / ("cli" + ext)).read_bytes() == blob,
                    f"{name} {ext} export mismatch")
        judged = data(base / "studio.json")["judgment"]
        require(event["judgment"] == judged and judged["status"] == samples[name] and
                judged["qualification"] == "LIMITED" and not judged["formal_pass"] and
                judged["smoke_pass"] == (samples[name] == "SMOKE_PASS"), name + " qualification")
        props = {e.get("name"): e.get("value") for e in ET.parse(base / "studio.xml").findall("properties/property")}
        for key in ("execution", "audit", "status", "qualification", "formal_pass", "smoke_pass"):
            value = judged[key]
            require(props[key] == (str(value).lower() if isinstance(value, bool) else value), f"{name} {key}")
        if name == "truncated":
            require(judged["first_cause"]["kind"] == "MARKER_TRUNCATED", "orphan marker")
        if name == "changed":
            require((base / "after-selection.log").read_bytes() != (base / "input.log").read_bytes(),
                    "missing external replacement")
    cancel, = at("cancel-export")
    original = (folder / "collision-preserved.txt").read_bytes()
    require(cancel["cancelled-target-absent"] and original == b"original file\n" and
            sha(original) == cancel["file-preserved"], "overwrite was not cancelled")
    preserved, = at("preserved")
    require(preserved["project-after"] == preserved["project-before"] and
            preserved["history-after"] == preserved["history-before"] and
            preserved["files"] >= 24 and preserved["task"] == "FAIL", "external audit changed the source project")
    require([a["menu"] for a in at("open-menu") if a["visible-audit"]] == ["fileMenu", "zoneTaskMenu"]
            and len(at("keyboard")) == 1, "visible external audit routes")
    return {"comparisons": len(events), "exports": len(exports), "expected": samples}


LOCATIONS = {"gp01-evidence": "GP01/GP01-01", "gp02-evidence": "GP02/GP02-01",
             "on05-table-evidence": "ON05/ON05-01", "on05-f4-evidence": "ON05/ON05-02"}


def verify(directory, platform=None):
    """Read the untouched runner layout or the published per-AC layout."""
    def evidence(leaf):
        if platform:
            return directory / LOCATIONS[leaf] / platform / leaf
        return directory / leaf
    output = {"GP01": check_gp01(evidence("gp01-evidence")),
              "GP02": check_gp02(evidence("gp02-evidence")),
              "F4": check_f4(evidence("on05-f4-evidence"))}
    for key, script, path in (
            ("F2", ROOT / "native/tests/on05_table_evidence.py", "on05-table-evidence"),
            ("F4-physical", Path(__file__).with_name("check_on05_f4.py"), "on05-f4-evidence")):
        # -I also ignores PYTHONOPTIMIZE. F2 uses asserts as test oracles.
        result = subprocess.run([sys.executable, "-I", "-B", str(script), str(evidence(path))],
                                stdout=subprocess.PIPE, check=True)
        output[key] = json.loads(result.stdout) if key == "F2" else result.stdout.decode().strip()
    if output["F2"]["environment"]["platform"] == "xcb":
        handoff = evidence("gp01-evidence")
        outcome = check_compact(handoff / "compact-xcb", data(handoff / "full-cli.json"))
        require((handoff / "compact-xcb.exit").read_text().strip() == "0" and outcome["platform"] == "xcb",
                "missing compact X11 receiver")
        output["GP01"]["compact-xcb"] = outcome
    return output


def published(root):
    from run_wave4 import AFFECTED, REQUIRED, ADDITIONAL, CASES
    from reconcile_ctest import reconcile
    runs = root / "ON05/ON05-01"
    regression = runs / "regression"
    summary = reconcile(regression / "svut-test-inventory.txt", regression / "discovery.json",
                        regression / "results.xml")
    expected = set(AFFECTED) | REQUIRED | set(ADDITIONAL) | set(CASES)
    require(summary == data(regression / "counts.json") and
            {n for n, v in summary["execution"].items() if v == "PASS"} == expected and
            set((regression / "requested.txt").read_text().splitlines()) == expected and
            (regression / "ctest.exit").read_text().strip() == "0", "incomplete CTest rerun")
    require(data(runs / "xcb/exit.json") == dict.fromkeys(CASES, 0), "missing Xcb runs")
    require((regression / "subject").read_bytes() == (runs / "xcb/subject").read_bytes(),
            "different Qt subjects")
    checked = {}
    for platform in ("offscreen", "xcb"):
        actual = verify(root, platform)
        require(actual == data(runs / platform / "verified.json") and
                actual["F2"]["environment"]["platform"] == platform, platform + " disagrees with raw data")
        checked[platform] = actual
    return checked


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--published", action="store_true", help="check docs/delivery/v3/evidence and both Qt runs")
    args = parser.parse_args()
    result = published(args.directory) if args.published else verify(args.directory)
    print(json.dumps(result, ensure_ascii=False, indent=2))
