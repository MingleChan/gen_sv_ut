"""Reject stale GUI receipts, CLI skips relabeled as runs and mismatched builds."""
import json
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory
import unittest
import xml.etree.ElementTree as ET

from check_wave4_keyboard import check_focus
from check_wave4_release import (ROOT, bind_actions, check_tails, cli_check, compare_examples, files, history_reveal,
                                 local_install, negative_extracts, quickstart, same_table, sha, studio_install, verify,
                                 visible_values)


EVIDENCE = ROOT / "docs/delivery/v3/evidence"
HOST = EVIDENCE / "ON05/ON05-01/regression"
GUEST = EVIDENCE / "ON03/ON03-02/isolated-policy"


class Release(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.sample = Path(temp.name)

    def cli(self):
        shutil.copytree(HOST / "cli", self.sample / "cli")
        for name in ("subject", "sha256.json"):
            shutil.copyfile(HOST / name, self.sample / name)
        return self.sample / "cli"

    def test_complete(self):
        report = verify(EVIDENCE)
        self.assertEqual(report["gui"]["PASS"], 69)
        self.assertEqual(report["installed_F1"], 10)
        self.assertEqual(report["paired_F1"], 10)
        self.assertEqual(report["visible_tails"], 36)
        self.assertEqual(report["palette_reruns"], {"ctest": 3, "offscreen": 36, "xcb": 8})
        self.assertEqual(report["cli"]["host"], {"PASS": 91, "SKIPPED": 2})
        self.assertEqual(len(report["files"]), 6)

    def test_swapped_actual_and_expected(self):
        for ac, leaf, old, new, reason in (
                ("01", "table", "期望 4095，实测 -4096", "期望 -4096，实测 4095", "F2 wrong first error"),
                ("02", "f4", "期望 0x0026，实测 0x0027", "期望 0x0027，实测 0x0026", "F4 displayed value")):
            f2 = EVIDENCE / "ON05/ON05-01/xcb/on05-table-evidence/actions.jsonl"
            f4 = EVIDENCE / "ON05/ON05-02/xcb/on05-f4-evidence/actions.jsonl"
            source = EVIDENCE / f"ON05/ON05-{ac}/xcb/on05-{leaf}-evidence/actions.jsonl"
            altered = self.sample / "swapped.jsonl"
            altered.write_text(source.read_text().replace(old, new))
            with self.subTest(leaf=leaf), self.assertRaisesRegex(ValueError, reason):
                visible_values(altered if source == f2 else f2, altered if source == f4 else f4)

    def altered_gui_example(self, label, change, reason):
        shutil.copytree(HOST / "shots/raw", self.sample / "gui")
        record = self.sample / "gui" / label / "result.json"
        doc = json.loads(record.read_bytes())
        change(doc["backend_result"])
        record.write_text(json.dumps(doc))
        with self.assertRaisesRegex(ValueError, reason):
            compare_examples(self.sample / "gui", HOST / "local-install")

    def test_unrelated_auxiliary_id(self):
        def change(run):
            run["audit"]["auxiliary_receipts"][0]["id"] = "p09_" + "a" * 24
        self.altered_gui_example("csr-datapath-fault", change, "auxiliary receipt differs")

    def test_reassigned_event_identity(self):
        def change(run):
            run["event_identity"]["run_id"] += "-other"
        self.altered_gui_example("external-sram-normal", change, "wrong event identity")

    def test_installed_diagnostic_parity(self):
        def change(run):
            run["judgment"]["reason"] = "unrelated reason"
        self.altered_gui_example("alu-pipeline-fault", change, "CLI and GUI differ")

    def test_wrong_receipts_with_same_gp02_result(self):
        log = (HOST.parent / "xcb/gp02_audit_ui.log").read_text()
        suite = EVIDENCE / "GP02/GP02-01"
        bind_actions(log, suite / "xcb/gp02-evidence")
        with self.assertRaisesRegex(ValueError, "GUI actions differ"):
            bind_actions(log, suite / "offscreen/gp02-evidence")

    def test_wrong_replay_order(self):
        folder = EVIDENCE / "ON05/ON05-02/xcb/on05-f4-evidence"
        lines = (folder / "actions.jsonl").read_text() + (folder / "replays/actions.jsonl").read_text()
        with self.assertRaisesRegex(ValueError, "GUI actions differ"):
            bind_actions(lines, folder, replay=True)

    def test_golden_value_changed_after_repair(self):
        rel = Path("regression/on04-f2-evidence")
        shutil.copytree(HOST.parent / rel, self.sample / rel)
        for mode in ("offscreen", "xcb"):
            for run in ("parent", "warm"):
                path = Path(mode) / "on05-table-evidence" / run / "inputs.json"
                (self.sample / path.parent).mkdir(parents=True)
                shutil.copyfile(HOST.parent / path, self.sample / path)
        inputs = self.sample / "xcb/on05-table-evidence/warm/inputs.json"
        rows = json.loads(inputs.read_bytes())
        rows["rows"][1]["result"] = "-4096"
        inputs.write_text(json.dumps(rows, indent=2) + "\n")
        with self.assertRaisesRegex(ValueError, "F2 input or golden value changed"):
            same_table(self.sample)

    def test_quickstart_paste_matches_the_independent_import(self):
        table = json.loads((HOST / "on04-f2-evidence/normal/inputs.json").read_bytes())
        fields = ("in_valid", "a", "b", "result")
        block = "\n".join("\t".join(row[k] for k in fields) for row in table["rows"])
        for page in ("V3_QUICKSTART.md", "delivery/v3/ON02/README.md"):
            with self.subTest(page=page):
                guide = (ROOT / "docs" / page).read_text()
                self.assertIn("~~~text\n" + block + "\n~~~", guide)
        expression = "saturated <= sum > 4095 ? 4095 : sum < -4096 ? -4096 : sum;"
        source = (ROOT / "native/tests/fixtures/on02/rtl/sat_add13.sv").read_text()
        self.assertEqual(source.count(expression), 1)
        self.assertIn("`" + expression + "`", (ROOT / "docs/V3_QUICKSTART.md").read_text())

    def test_guide_swapped_dut(self):
        shutil.copytree(HOST / "guide", self.sample / "guide")
        inputs = Path("on04-f2-evidence/normal/inputs.json")
        (self.sample / inputs.parent).mkdir(parents=True)
        shutil.copyfile(HOST / inputs, self.sample / inputs)
        relative = "source/rtl/sat_add13.sv"
        shutil.copyfile(HOST / "guide/normal" / relative, self.sample / "guide/wrap" / relative)
        with self.assertRaisesRegex(ValueError, "guide DUT mismatch wrap"):
            quickstart(self.sample, json.loads((HOST / "sha256.json").read_bytes())["svut"])

    def compact_tail(self):
        case = "logical-800x560-scale1"
        folder = HOST / "keyboard" / case
        for image in folder.glob("*-129bit-tail-visible.png"):
            shutil.copyfile(image, self.sample / image.name)
        shutil.copyfile(folder / "studio.log", self.sample / "studio.log")
        return next(r["requested"] for r in json.loads((HOST / "keyboard/summary.json").read_bytes())
                    if r["case"] == case)

    def test_early_or_missing_palette_input(self):
        trial = HOST.parent / "review/palette"
        log = (trial / "managed/800x560/studio.log").read_text()
        check_focus(log, "xcb", 2)
        with self.assertRaisesRegex(ValueError, "own keyboard focus"):
            check_focus(log.replace('"commandPaletteInput"', '"overviewPrimary"'), "xcb", 2)
        with self.assertRaisesRegex(ValueError, "focus record count"):
            check_focus((trial / "before-managed/800x560/studio.log").read_text(), "xcb", 2)

    def test_tail_clipped_despite_readable_flag(self):
        specs = self.compact_tail()
        path = self.sample / "studio.log"
        lines = path.read_text().splitlines()
        i = next(i for i, s in enumerate(lines) if '"wide-first-error-tail"' in s and '"settled"' in s)
        event = json.loads(lines[i])
        self.assertIs(event["readable"], True)
        event["visible-height"] = 1
        lines[i] = json.dumps(event)
        path.write_text("\n".join(lines))
        with self.assertRaisesRegex(ValueError, "first-error suffix outside viewport"):
            check_tails(self.sample, specs)

    def test_tail_settled_trace_missing(self):
        specs = self.compact_tail()
        path = self.sample / "studio.log"
        lines = path.read_text().splitlines()
        path.write_text("\n".join(s for s in lines if '"wide-first-error-tail"' not in s or '"settled"' not in s))
        with self.assertRaisesRegex(ValueError, "incomplete tail observations"):
            check_tails(self.sample, specs)

    def test_tail_old_frame_with_passing_trace(self):
        specs = self.compact_tail()
        name = specs[0]["name"]
        old = HOST.parent / "before/33266c8/screens" / name / (name + "-light-129bit-tail-visible.png")
        shutil.copyfile(old, self.sample / old.name)
        with self.assertRaisesRegex(ValueError, "clipped first-error band"):
            check_tails(self.sample, specs)

    def test_clipped_row_even_with_true_hit(self):
        # Keep the GUI true flag and alter only the geometry to the recorded failing viewport.
        doc = ET.parse(HOST / "results.xml")
        output = doc.find(".//testcase[@name='run_history_ui']/system-out")
        row = next(s for s in output.text.splitlines() if s.startswith("history-selected-row "))
        output.text = output.text.replace(row, row.split("QRegion")[0] + "QRegion(0,0 429x29) true", 1)
        doc.write(self.sample / "results.xml")
        with self.assertRaisesRegex(ValueError, "history row center outside viewport"):
            history_reveal(self.sample)

    def test_manual_scroll_overridden(self):
        doc = ET.parse(HOST / "results.xml")
        output = doc.find(".//testcase[@name='run_history_ui']/system-out")
        row = next(s for s in output.text.splitlines() if s.startswith("history-manual-scroll "))
        start, position, _ = row.split()[1:]
        output.text = output.text.replace(row, f"history-manual-scroll {start} {position} {start}")
        doc.write(self.sample / "results.xml")
        shutil.copytree(HOST / "shots", self.sample / "shots")
        with self.assertRaisesRegex(ValueError, "history overwrote manual scroll"):
            history_reveal(self.sample)

    def test_installed_studio_code_changed(self):
        logs = HOST / "local-install"
        shutil.copyfile(logs / "installed.sha256", self.sample / "installed.sha256")
        report = json.loads((logs / "studio-elf.json").read_bytes())
        report["installed"]["text_sha256"] = "0" * 64
        (self.sample / "studio-elf.json").write_text(json.dumps(report))
        with self.assertRaisesRegex(ValueError, "different installed Studio executable"):
            studio_install(self.sample, json.loads((HOST / "sha256.json").read_bytes())["svut-studio"])

    def swapped_log(self, replace_sidecar, expected_error):
        root = self.sample / "local"
        shutil.copytree(HOST / "local-install", root)
        label = "alu-pipeline-normal"
        normal, fault = root / label, root / "alu-pipeline-fault"
        raw = (fault / "simulation.log").read_bytes()
        (normal / "simulation.log").write_bytes(raw)
        if replace_sidecar:
            shutil.copyfile(fault / "simulation.log.provenance.json", normal / "simulation.log.provenance.json")
        for name in ("result.json", "run.json"):
            doc = json.loads((normal / name).read_bytes())
            run = doc["backend_result"]
            run["log"], run["log_sha256"] = raw.decode(), sha(raw)
            if replace_sidecar:
                sidecar = (normal / "simulation.log.provenance.json").read_bytes()
                run["provenance"] = json.loads(sidecar)
                run["exported_evidence"].update({"simulation.log": sha(raw),
                                                 "simulation.log.provenance.json": sha(sidecar)})
            (normal / name).write_text(json.dumps(doc))
        samples = json.loads((root / "samples.json").read_bytes())
        samples[0]["log"] = sha(raw)
        (root / "samples.json").write_text(json.dumps(samples))
        with self.assertRaisesRegex(ValueError, expected_error):
            local_install(root, (HOST / "subject").read_text().strip(),
                          json.loads((HOST / "sha256.json").read_bytes())["svut"])

    def test_real_fault_log_in_normal_result(self):
        self.swapped_log(False, "inconsistent log provenance")

    def test_real_fault_log_and_sidecar_in_normal_result(self):
        self.swapped_log(True, "simulator field counters differ")

    def test_zero_checks_in_installed_run(self):
        logs = self.sample / "local"
        shutil.copytree(HOST / "local-install", logs)
        for name in ("result.json", "run.json"):
            file = logs / "alu-pipeline-normal" / name
            data = json.loads(file.read_bytes())
            data["backend_result"]["audit"]["obligations"] = []
            file.write_text(json.dumps(data))
        with self.assertRaisesRegex(ValueError, "wrong or missing field checks"):
            local_install(logs, (HOST / "subject").read_text().strip(),
                          json.loads((HOST / "sha256.json").read_bytes())["svut"])

    def test_missing_file(self):
        folder = self.sample / "evidence"
        shutil.copytree(EVIDENCE / "GP01/GP01-02", folder)
        (folder / "xcb-negatives.jsonl").unlink()
        with self.assertRaisesRegex(ValueError, "missing files"):
            files(folder)

    def test_appended_verdict(self):
        folder = self.sample / "evidence"
        shutil.copytree(EVIDENCE / "GP02/GP02-02", folder)
        with (folder / "offscreen-negatives.jsonl").open("ab") as sink:
            sink.write(b'{"formal_pass":true}\n')
        with self.assertRaisesRegex(ValueError, "changed evidence"):
            files(folder)

    def edited_excerpt(self, package, edit):
        for platform in ("offscreen", "xcb"):
            src = Path(package) / (package + "-01") / platform / (package.lower() + "-evidence")
            (self.sample / src).mkdir(parents=True)
            shutil.copyfile(EVIDENCE / src / "actions.jsonl", self.sample / src / "actions.jsonl")
        dest = Path(package) / (package + "-02")
        folder = self.sample / dest
        shutil.copytree(EVIDENCE / dest, folder)
        edit(folder)
        # Reproduce an accidental publication of the wrong subset with a matching checksum file.
        entries = [sha(f.read_bytes()) + "  " + f.relative_to(folder).as_posix()
                   for f in sorted(folder.rglob("*")) if f.is_file() and f.name != "SHA256SUMS"]
        (folder / "SHA256SUMS").write_text("\n".join(entries) + "\n")
        self.assertEqual(len(entries), files(folder))
        with self.assertRaisesRegex(ValueError, "misattributed excerpt"):
            negative_extracts(self.sample, package)

    def test_missing_with_rebuilt_manifest(self):
        self.edited_excerpt("GP01", lambda d: (d / "xcb-negatives.jsonl").unlink())

    def test_wrong_platform_with_rebuilt_manifest(self):
        self.edited_excerpt("GP01", lambda d: shutil.copyfile(
            d / "offscreen-negatives.jsonl", d / "xcb-negatives.jsonl"))

    def test_altered_with_rebuilt_manifest(self):
        def alter(directory):
            file = directory / "offscreen-negatives.jsonl"
            lines = file.read_bytes().splitlines(keepends=True)
            file.write_bytes(b"".join(lines[:-1]))
        self.edited_excerpt("GP02", alter)

    def test_relabel_skip_with_matching_counts(self):
        folder = self.cli()
        report = folder / "results.xml"
        doc = ET.parse(report)
        name = "regress_policy_mapped_authority"
        tc, = [tc for tc in doc.findall(".//testcase") if tc.get("name") == name]
        tc.set("status", "run")
        for node in tc.findall("skipped"):
            tc.remove(node)
        doc.write(report)
        counts = folder / "counts.json"
        summary = json.loads(counts.read_bytes())
        summary["execution"][name] = "PASS"
        summary["totals"] = {"PASS": 92, "SKIPPED": 1}
        counts.write_text(json.dumps(summary))
        with self.assertRaisesRegex(ValueError, "incorrect host CLI outcome"):
            cli_check(self.sample, GUEST)

    def test_new_build(self):
        folder = self.cli()
        (folder / "versions.sha256").write_text("0" * 64 + "  /other/svut\n")
        with self.assertRaisesRegex(ValueError, "mismatched CLI digest"):
            cli_check(self.sample, GUEST)

    def test_false_junit_summary(self):
        folder = self.cli()
        report = folder / "results.xml"
        doc = ET.parse(report)
        doc.getroot().set("skipped", "0")
        doc.write(report)
        with self.assertRaisesRegex(ValueError, "inconsistent JUnit summary"):
            cli_check(self.sample, GUEST)

    def test_different_source(self):
        folder = self.cli()
        (folder / "subject").write_text("0" * 40 + "\n")
        with self.assertRaisesRegex(ValueError, "source mismatch"):
            cli_check(self.sample, GUEST)


if __name__ == "__main__":
    unittest.main()
