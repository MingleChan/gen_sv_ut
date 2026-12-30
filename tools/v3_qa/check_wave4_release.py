#!/usr/bin/env python3
"""Reconcile the six public ON05 / GP01 / GP02 directories and separate CLI run."""
import argparse
from contextlib import redirect_stdout
from io import StringIO
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET

import check_policy_guest as guest
import check_on04_evidence as previous
from check_on04_f2_evidence import verify as verify_normal_and_fault
from check_wave4 import LOCATIONS, ROOT, check_gp02, data, published, require, sha
from check_wave4_examples import compare_examples, original_obligations
from check_wave4_keyboard import check_tails, verify_followup
from reconcile_ctest import reconcile
from run_wave4 import CASES


def files(directory):
    expected = {}
    for line in (directory / "SHA256SUMS").read_text().splitlines():
        digest, name = line.split("  ", 1)
        require(name not in expected and re.fullmatch("[a-f0-9]{64}", digest),
                f"duplicate name or invalid digest in {directory.name} {name}")
        expected[name] = digest
    require("acceptance.md" in expected, "missing acceptance page")
    actual = {}
    for path in directory.rglob("*"):
        require(not path.is_symlink(), f"unexpected link {path}")
        if path.is_file() and path != directory / "SHA256SUMS":
            name = path.relative_to(directory).as_posix()
            actual[name] = sha(path.read_bytes())
            require(actual[name] == expected.get(name), f"extra or changed evidence {path}")
    require(actual == expected, f"missing files {expected.keys() - actual.keys()}")
    return len(actual)


def selection(directory, tests, skipped, unselected, omitted):
    result = data(directory / "counts.json")
    actual = result["execution"]
    selected = {name for name, state in actual.items() if state != "NOT_RUN"}
    total = {"PASS": tests - skipped}
    if skipped:
        total["SKIPPED"] = skipped
    if unselected:
        total["NOT_RUN"] = unselected
    require(result["totals"] == total and result["registered"] == tests + unselected and
            len(result["omitted"]) == omitted, "registered test configuration changed")
    suite = ET.parse(directory / "results.xml").getroot()
    cases = suite.findall("testcase")
    wanted = ({"tests": str(tests), "skipped": str(skipped), "disabled": "0", "failures": "0"})
    require(all(suite.get(k) == v for k, v in wanted.items()) and len(cases) == tests and
            selected == {item.get("name") for item in cases}, "inconsistent JUnit summary or selected names")
    if (directory / "requested.txt").exists():
        names = (directory / "requested.txt").read_text().splitlines()
        require(len(names) == tests and set(names) == selected, "duplicate or unselected requested case")


def cli_check(directory, guest_root):
    cli = directory / "cli"
    checks = reconcile(cli / "svut-test-inventory.txt", cli / "discovery.json", cli / "results.xml")
    skip = {k for k, state in checks["execution"].items() if state == "SKIPPED"}
    require(checks == data(cli / "counts.json") and checks["registered"] == 93 and
            checks["totals"] == {"PASS": 91, "SKIPPED": 2} and
            (cli / "ctest.exit").read_text().strip() == "0" and
            (cli / "counts.exit").read_text().strip() == "1", "incorrect host CLI outcome")
    require((cli / "subject").read_bytes() == (directory / "subject").read_bytes() and
            not (cli / "status").read_text().strip(), "CLI source mismatch")
    mode = (cli / "svut-test-inventory.txt").read_text()
    for entry in ("installed_native: cli-only", "project_ir_formal: static-only",
                  "generic_scenario_formal: static-only", "obligation_contract: four-state-only"):
        require("COVERAGE_MODE " + entry in mode, "missing toolchain limits for " + entry)
    xml = ET.parse(cli / "results.xml").getroot()
    obligation, = [tc for tc in xml.findall(".//testcase") if tc.get("name") == "obligation_contract"]
    require("SKIP class simulation" in obligation.findtext("system-out", ""), "class status changed")
    supplement = guest.verify(guest_root)
    require(skip == set(supplement["seconds"]), "different host skips and guest runs")
    selection(cli, tests=93, skipped=2, unselected=0, omitted=149)
    binary = data(directory / "sha256.json")["svut"]
    for f in (guest_root / "host-binaries.sha256", cli / "versions.sha256"):
        values = {h for k, h in guest.hashes(f).items() if Path(k).name == "svut"}
        require(values == {binary}, f"mismatched CLI digest in {f}")
    return {"host": checks["totals"], "skipped": sorted(skip), "guest": supplement}


def negative_extracts(root, package):
    """Require exact excerpts of this run, even after checksum lists are rebuilt."""
    if package == "GP01":
        samples = set("""
            changed-byte missing-attachment missing-manifest extra-command diagnostic-replay-claim
            malformed-blockers no-blockers no-replay no-replay-qualification non-contained-full-replay-claim
            reproduction-replay-claim self-contained-with-blockers wrong-native-replay-directory
        """.split())
        screens = {s + suffix for s in samples for suffix in ("-verification.png", "-raw-json.png")}
        screens.update(("cancel-kept-previous-result.png", "full-stale-environment-approval-rejected.png"))
        key = "case"
        event_types = {"receiver-visible-fields-match-cli"}
        extras = {"actual-directory-picker-cancel", "changed-authority-environment-rejects-prior-approval"}
    elif package == "GP02":
        samples = set("truncated mismatch corrupt forged changed tail literal".split())
        screens = {s + ".png" for s in samples} | {"missing.png"}
        key = "sample"
        event_types = {"audit", "compare-export"}
        extras = {"cancel-export"}
    else:
        raise ValueError(package)
    expected = {("actual-window", file, "") for file in screens} | {(e, "", "") for e in extras}
    for action in event_types:
        types = [".json", ".xml"] if action == "compare-export" else [""]
        expected.update((action, s, ext) for s in samples for ext in types)
    for platform in ("offscreen", "xcb"):
        src = root / package / (package + "-01") / platform / (package.lower() + "-evidence")
        excerpt = root / package / (package + "-02") / (platform + "-negatives.jsonl")
        lines = []
        found = []
        for line in (src / "actions.jsonl").read_bytes().splitlines(keepends=True):
            row = json.loads(line)
            action = row["action"]
            identity = (action, row.get("file" if action == "actual-window" else key, ""), row.get("type", ""))
            if identity in expected:
                lines.append(line)
                found.append(identity)
        label = f"{package} {platform} negatives"
        require(set(found) == expected and len(found) == len(expected),
                f"{label}: incomplete source or duplicate event {expected - set(found)}")
        require(excerpt.is_file() and excerpt.read_bytes() == b"".join(lines),
                f"{label}: missing, changed or misattributed excerpt")


def visible_values(table, history):
    """Two numbers appearing somewhere in the same line do not identify their roles."""
    f2 = [json.loads(s) for s in table.read_bytes().splitlines()]
    selected = [e for e in f2 if e["action"] == "selected"]
    require(len(selected) == 2 and all(
        e["issue"] == "首错 · 事务 2 · 拍 3 · result · DIFF · 期望 4095，实测 -4096" and e["clicks"] == 1
        for e in selected), "F2 wrong first error labels or navigation")
    third, = [e for e in f2 if e["action"] == "transaction-3"]
    require(third["issue"] == "事务 3 · 拍 4 · result · DIFF · 期望 -4096，实测 4095",
            "F2 third transaction confused with first error")
    link, = [e for e in f2 if e["action"] == "lineage"]
    require("应检 4，已检 4 · 差异 0，漏检 0，未知 0 · 当前复测 · 父失败 " + link["parent"] in link["visible"],
            "F2 incomplete child or wrong parent")
    f4 = [json.loads(s) for s in history.read_bytes().splitlines()]
    next_actions = [e["next"] for e in f4 if e["action"] == "selected-first-failure"]
    expected = ["首错 · 事务 38 · 拍 38 · dout · DIFF · 期望 0x%04x，实测 0x%04x（原始值）" % (n, n + 1)
                for n in (38, 40, 40)]
    require(len(next_actions) == len(expected) and all(a.endswith(b) for a, b in zip(next_actions, expected)) and
            [e["navigation"] for e in f4 if e["action"] == "summary-to-first"] == [1, 1, 1],
            "F4 displayed value, project or navigation mismatch")


def same_table(home):
    """Bind both hot-retest paths to the independent normal and fault imports."""
    other = home / "regression/on04-f2-evidence"
    with redirect_stdout(StringIO()):
        verify_normal_and_fault(other)
    reference = (other / "normal/inputs.json").read_bytes()
    checks = [other / "wraparound"] + [
        home / mode / "on05-table-evidence" / record
        for mode in ("offscreen", "xcb") for record in ("parent", "warm")
    ]
    for run in checks:
        require((run / "inputs.json").read_bytes() == reference, f"F2 input or golden value changed in {run}")


def quickstart(directory, cli_digest):
    """The plain example and the GUI case with a transitive header use identical independent input."""
    at = directory / "guide"
    signature = (at / "guide.log").read_text().splitlines()[0]
    require(re.fullmatch("CLI " + cli_digest + " guide [0-9a-f]{64}", signature), "guide executable")
    reference = (directory / "on04-f2-evidence/normal/inputs.json").read_bytes()
    expected_source = (ROOT / "native/tests/fixtures/on02/rtl/sat_add13.sv").read_bytes()
    harnesses = set()
    for name in ("normal", "wrap"):
        fault = name == "wrap"
        exits = [int((at / f"{name}-{action}.exit").read_text()) for action in ("create", "layout", "startup", "quick")]
        require(exits == [0, 0, 0, int(fault)], f"installed project {name} failed")
        rtl = (at / name / "source/rtl/sat_add13.sv").read_bytes()
        reference_rtl = expected_source.replace(b"sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum", b"sum") \
            if fault else expected_source
        run = data(at / f"{name}-quick.json")
        source, = run["compiled_sources"]
        require(rtl == reference_rtl and source["sha256"] == sha(rtl), f"guide DUT mismatch {name}")
        require((at / name / "svut.table.json").read_bytes() == reference and
                run["table"]["sha256"] == sha(reference) and
                data(at / f"{name}-layout.json")["binding"] == json.loads(reference)["binding"],
                f"guide golden mismatch {name}")
        original_obligations(at / (name + "-evidence"), run)
        harnesses.add(run["generated_harness_sha256"])
        obligation, = run["audit"]["obligations"]
        expected = dict(channel="quick", txn="2", cycle="3", kind="DIFF",
                        field="result", expected="0fff", actual="1000") if fault else None
        j = run["judgment"]
        require(obligation["required"] == obligation["checked"] == 4 and
                obligation["missed"] == obligation["unknown"] == obligation["waived"] == 0 and
                obligation["diff"] == (2 if fault else 0) and run["audit"]["first_issue"] == expected and
                j["qualification"] == "LIMITED" and j["formal_pass"] is False and
                j["status"] == ("FAIL" if fault else "SMOKE_PASS") and j["smoke_pass"] is (not fault),
                f"guide verdict mismatch {name}")
    require(len(harnesses) == 1, "guide testbench changed with DUT")


def bind_actions(log, folder, replay=False):
    """Reject a valid receipt copied from a different run with identical totals."""
    actual = [line for line in log.splitlines() if line.startswith('{"') and '"action":' in line]
    expected = (folder / "actions.jsonl").read_text().splitlines()
    if replay:
        # F4 closes and reopens project B before it reports the parent test's final action.
        extra = (folder / "replays/actions.jsonl").read_text().splitlines()
        require(extra and expected and json.loads(expected[-1])["action"] == "finished",
                "missing F4 replay completion")
        expected[-1:-1] = extra
    require(expected and actual == expected, f"GUI actions differ from test output in {folder}")


def recorded_actions(root, small):
    home = root / "ON05/ON05-01"
    logs = previous.actual_tests(home / "regression/results.xml")
    for mode in ("offscreen", "xcb"):
        for name, leaf in CASES.items():
            log = logs[name] if mode == "offscreen" else (home / mode / (name + ".log")).read_text()
            folder = root / LOCATIONS[leaf] / mode / leaf
            bind_actions(log, folder, replay=name == "on05_f4_ui")
            if name == "gp01_verify_ui":
                bind_actions((folder / "compact.log").read_text(), folder / "compact")
                if mode == "xcb":
                    bind_actions((folder / "compact-xcb.log").read_text(), folder / "compact-xcb")
    bind_actions((small / "test.log").read_text(), small / "out")


def previous_contracts(directory):
    outputs = previous.actual_tests(directory / "results.xml")
    with redirect_stdout(StringIO()) as transcript:
        previous.verify_examples(directory, outputs["blueprint_early_ui"])
        previous.verify_history(directory, outputs["on03_gui_policy_contract"])
        previous.verify_link_replacement(directory)
        previous.verify_runtime(directory)
        previous.verify_missing_table_tool(directory)
        verify_normal_and_fault(directory / "on04-f2-evidence")
    require(transcript.getvalue() == (directory / "previous-contracts.log").read_text(),
            "ON04 replay disagrees with the archived check")


def history_reveal(directory):
    """Verify the selected row after layout changes and the subsequent manual scroll."""
    report = ET.parse(directory / "results.xml")
    test, = [t for t in report.findall(".//testcase") if t.get("name") == "run_history_ui"]
    require(test.get("status") == "run", "missing history run")
    lines = test.findtext("system-out", "").splitlines()
    check_history_observations(lines, directory)
    extra = directory / "history-xcb"
    require((extra / "subject").read_bytes() == (directory / "subject").read_bytes() and
            not (extra / "status").read_text().strip() and (extra / "test.exit").read_text().strip() == "0",
            "different X11 history candidate")
    inputs = {Path(k).name: value for k, value in guest.hashes(extra / "inputs.sha256").items()}
    require(inputs.keys() == {"run_history_ui_test", "svut", "demo_alu.sv"} and
            inputs["svut"] == data(directory / "sha256.json")["svut"] and
            inputs["demo_alu.sv"] == sha((ROOT / "examples/demo_alu.sv").read_bytes()),
            "different X11 history input")
    check_history_observations((extra / "test.log").read_text().splitlines(), extra)


def check_history_observations(lines, directory):
    observed = [line for line in lines if line.startswith("history-selected-row ")]
    require(len(observed) == 3, "missing history visibility observations")
    for i, (line, height) in enumerate(zip(observed, (780, 740, 780)), 1):
        match = re.fullmatch(rf"history-selected-row {height} QRect\((-?\d+),(-?\d+) (\d+)x(\d+)\) "
                             r"QRegion\((-?\d+),(-?\d+) (\d+)x(\d+)\) true", line)
        require(match, f"history selection not hit after resize {i}")
        x, y, w, h, left, top, width, depth = map(int, match.groups())
        require(w > 0 and h > 0 and left <= x + (w - 1) // 2 < left + width and
                top <= y + (h - 1) // 2 < top + depth, f"history row center outside viewport {i}")
        image = (directory / "shots" / f"history-selected-{i}-{height}.png").read_bytes()
        require(image.startswith(b"\x89PNG\r\n\x1a\n") and len(image) > 200 and
                int.from_bytes(image[16:20], "big") == 1320 and
                int.from_bytes(image[20:24], "big") == height, f"history window frame {i}")
    scroll = [line for line in lines if line.startswith("history-manual-scroll ")]
    require(len(scroll) == 1 and lines.index(scroll[0]) > lines.index(observed[-1]), "missing manual scroll")
    before, manual, after = map(int, scroll[0].split()[1:])
    require(before > manual >= 0 and manual == after, "history overwrote manual scroll")


def studio_install(logs, studio_digest):
    # The local CMake install strips its private build-tree RUNPATH.
    report = data(logs / "studio-elf.json")
    built, installed = report["build"], report["installed"]
    keys = ("build_id", "size", "text_sha256", "sections", "except_dynamic_and_dynstr", "dependencies")
    manifests = guest.hashes(logs / "installed.sha256")
    require(built["sha256"] == studio_digest and installed["sha256"] == manifests["apps/bin/svut-studio"] and
            built["sha256"] != installed["sha256"] and built["runpath"] and not installed["runpath"] and
            all(built[key] and built[key] == installed[key] for key in keys) and
            re.fullmatch("[0-9a-f]{64}", built["text_sha256"]) and
            "libQt6Widgets.so.6" in built["dependencies"], "different installed Studio executable")


def local_install(logs, subject, cli_digest):
    require((logs / "subject").read_text().strip() == subject and not (logs / "status").read_text().strip()
            and (logs / "start.exit").read_text().strip() == "0", "installed GUI startup")
    binaries = guest.hashes(logs / "installed.sha256")
    require(set(binaries) == {"apps/bin/svut", "apps/bin/svut-studio"} and
            binaries["apps/bin/svut"] == cli_digest, "wrong installed CLI")
    # The scoreboards may check more than one field per beat.
    expectations = {"alu-pipeline": (24, 12), "rv-fifo": (12, 12), "csr-datapath": (3, 3),
                    "round-robin-arbiter": (29, 8), "external-sram": (5, 4)}
    models = data(logs / "catalog.json")["blueprints"]
    require(len(models) == len(expectations) and {r["id"] for r in models} == set(expectations), "F1 catalog")
    checked = []
    for model, (total, differences) in expectations.items():
        for variant in ("normal", "fault"):
            label = f"{model}-{variant}"
            folder = logs / label
            good = variant == "normal"
            r = data(folder / "result.json")
            require(r == data(folder / "run.json") and r["id"] == model and r["variant"] == variant and
                    r["source_verified"] and r["verification_pass"] is good and r["formal_signoff"] is False,
                    label + " mismatched result")
            require([int((folder / (k + ".exit")).read_text()) for k in ("generate", "preview", "run")] ==
                    [0, 0, int(not good)], label + " unexpected exit")
            a = r["backend_result"]
            j = a["judgment"]
            require(a["actual_level"] == "L1" and a["backend"]["name"] == "icarus" and
                    j["status"] == ("SMOKE_PASS" if good else "FAIL") and j["qualification"] == "LIMITED" and
                    j["formal_pass"] is False and j["smoke_pass"] is good and
                    r["status"] == ("smoke_pass" if good else "fault_reproduced"), label + " wrong verdict")
            actual = a["audit"]["obligations"]
            require(sum(o["checked"] for o in actual) == total and all(
                o["required"] == o["checked"] > 0 and o["missed"] == o["unknown"] == o["waived"] == 0
                for o in actual) and sum(o["diff"] for o in actual) == (0 if good else differences),
                label + " wrong or missing field checks")
            original_obligations(folder, a)
            raw = (folder / "simulation.log").read_bytes()
            wave = (folder / "quick.vcd").read_bytes()
            require(raw == a["log"].encode() and sha(raw) == a["log_sha256"] and
                    a["generated_harness_sha256"] == sha((folder / "golden-light.sv").read_bytes()) and
                    a["provenance"] == data(folder / "simulation.log.provenance.json") and
                    a["waveform_observed"] is True and b"$enddefinitions" in wave, label + " missing artifacts")
            checked.append(dict(model=model, variant=variant, status=r["status"], formal_signoff=False,
                                log=sha(raw), vcd=sha(wave)))
    require(data(logs / "samples.json") == checked, "different installed F1 reports")
    return len(checked)


def verify(root):
    inventory = {}
    for package in ("ON05", "GP01", "GP02"):
        for number in ("01", "02"):
            name = package + "-" + number
            inventory[name] = files(root / package / name)
        if package in ("GP01", "GP02"):
            negative_extracts(root, package)
    receipts = published(root)
    home = root / "ON05/ON05-01"
    regression = home / "regression"
    selection(regression, tests=69, skipped=0, unselected=127, omitted=46)
    history_reveal(regression)
    same_table(home)
    previous_contracts(regression)
    subject = (regression / "subject").read_text().strip()
    require(re.fullmatch("[0-9a-f]{40}", subject) and
            (home / "offscreen/subject").read_text().strip() == subject, "Qt subject mismatch")
    small = root / "GP02/GP02-01/review/xcb800"
    recorded_actions(root, small)
    require((small / "subject").read_text().strip() == subject and
            (small / "test.exit").read_text().strip() == "0" and not (small / "status").read_text().strip(),
            "different or incomplete compact GP02 run")
    hashes = {Path(k).name: v for k, v in guest.hashes(small / "versions.sha256").items()}
    require(set(hashes) == {"svut", "gp02_audit_ui_test"} and
            hashes["svut"] == data(regression / "sha256.json")["svut"], "different compact CLI")
    require(check_gp02(small / "out") == data(small / "check.json") == receipts["xcb"]["GP02"],
            "compact GP02 outcomes differ")
    for event in (small / "out/actions.jsonl").read_text().splitlines():
        row = json.loads(event)
        if row["action"] == "actual-window":
            require(0 < row["width"] <= 800 and 0 < row["height"] <= 560, "GP02 window overflows")
    for change in data(home / "redactions.json"):
        path = home / change["file"]
        require(path.is_relative_to(home) and ".." not in path.parts and
                path.name in ("ctest.log", "results.xml") and
                sha(path.read_bytes()) == change["published_sha256"] and
                change["published_sha256"] != change["original_sha256"], "incorrect public file receipt")
    for platform in ("offscreen", "xcb"):
        sample = receipts[platform]
        visible_values(home / platform / "on05-table-evidence/actions.jsonl",
                       root / "ON05/ON05-02" / platform / "on05-f4-evidence/actions.jsonl")
        require(len(sample["F2"]["runs"]) == 14 and sample["GP01"]["comparisons"] == 17 and
                sample["GP02"]["comparisons"] == 16 and sample["GP02"]["exports"] == 32,
                f"incomplete {platform} evidence")
    matrix = data(regression / "keyboard/summary.json")
    require(len(matrix) == len({m["case"] for m in matrix}) == 17 and
            all(m["studio"] == m["probe"] == "PASS" and not m["native_physical_monitors"] for m in matrix),
            "incomplete lab keyboard profiles")
    profiles = [screen["name"] + "-" + theme for row in matrix for screen in row["requested"]
                for theme in ("light", "dark")]
    require(len(profiles) == len(set(profiles)) == 36, "wrong theme/screen coverage")
    tails = sum(check_tails(regression / "keyboard" / m["case"], m["requested"]) for m in matrix)
    require(tails == 36, "missing first-error suffix checks")
    shots = {image.name for image in (regression / "keyboard").rglob("*.png")}
    require(shots == {profile + "-" + frame + ".png" for profile in profiles for frame in
                      ("actual-failed-overview", "129bit-selected", "129bit-tail-visible",
                       "complete-path-and-task", "actual-keyboard-stop", "actual-keyboard-retry")},
            "missing recorded keyboard frame")
    installed = local_install(regression / "local-install", subject, hashes["svut"])
    quickstart(regression, hashes["svut"])
    studio_install(regression / "local-install", data(regression / "sha256.json")["svut-studio"])
    paired = compare_examples(regression / "shots/raw", regression / "local-install")
    require(len(paired) == installed, "incomplete F1 comparison")
    return {"commit": subject, "files": inventory, "installed_F1": installed,
            "paired_F1": len(paired), "visible_tails": tails, "palette_reruns": verify_followup(home),
            "cli": cli_check(regression, root / "ON03/ON03-02/isolated-policy"),
            "gui": data(regression / "counts.json")["totals"], "qt": list(receipts)}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, nargs="?", default=ROOT / "docs/delivery/v3/evidence")
    print(json.dumps(verify(parser.parse_args().directory), indent=2))
