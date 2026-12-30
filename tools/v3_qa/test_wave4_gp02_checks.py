"""Exercise complete GP02 report checks on published evidence or a supplied runner directory."""
import argparse
import json
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET

from wave4_gp02_checks import ROOT, check_exports


EVIDENCE = ROOT / "docs/delivery/v3/evidence/GP02/GP02-01/xcb/gp02-evidence"


class CompleteExports(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.data = Path(scratch.name) / "evidence"
        shutil.copytree(EVIDENCE, self.data)

    def update_json(self, case, edit):
        directory = self.data / case
        report = json.loads((directory / "studio.json").read_bytes())
        edit(report)
        raw = json.dumps(report, ensure_ascii=False).encode()
        for name in ("cli.json", "studio.json"):
            (directory / name).write_bytes(raw)

    def test_complete(self):
        check_exports(self.data)

    def test_missing_first_issue_in_both_json(self):
        self.update_json("failure", lambda doc: doc.update(first_issue=None))
        with self.assertRaisesRegex(ValueError, "failure: incorrect JSON first_issue"):
            check_exports(self.data)

    def test_changed_sample_value(self):
        self.update_json("failure", lambda doc: doc["first_issue"].update(actual="0fff"))
        with self.assertRaisesRegex(ValueError, "failure: incorrect JSON first_issue"):
            check_exports(self.data)

    def test_changed_qualified_counts(self):
        self.update_json("failure", lambda doc: doc["obligations"][0].update(checked=3, diff=0))
        with self.assertRaisesRegex(ValueError, "failure: incorrect JSON obligations"):
            check_exports(self.data)

    def test_changed_legacy_counts(self):
        self.update_json("missed", lambda doc: doc["fields"][0].update(checked=1, missed=0))
        with self.assertRaisesRegex(ValueError, "missed: incorrect JSON fields"):
            check_exports(self.data)

    def test_wrong_sidecar_cause(self):
        for case in ("truncated", "mismatch", "corrupt", "forged"):
            with self.subTest(case=case):
                def change(doc):
                    doc["judgment"]["first_cause"]["kind"] = "UNRELATED"
                    doc["judgment"]["failure_sources"][0]["kind"] = "UNRELATED"
                self.update_json(case, change)
                with self.assertRaisesRegex(ValueError, case + ": incorrect JSON judgment"):
                    check_exports(self.data)
                for name in ("studio.json", "cli.json"):
                    shutil.copyfile(EVIDENCE / case / name, self.data / case / name)

    def test_wrong_tail_line(self):
        self.update_json("tail", lambda doc: doc["judgment"]["first_cause"].update(line=1))
        with self.assertRaisesRegex(ValueError, "tail: incorrect JSON judgment"):
            check_exports(self.data)

    def test_wrong_audit_reason(self):
        self.update_json("mismatch", lambda doc: doc.update(reason="malformed backend provenance sidecar"))
        with self.assertRaisesRegex(ValueError, "mismatch: incorrect JSON reason"):
            check_exports(self.data)

    def test_false_formal_pass(self):
        self.update_json("quick", lambda doc: doc["judgment"].update(formal_pass=True))
        with self.assertRaisesRegex(ValueError, "quick: incorrect JSON judgment"):
            check_exports(self.data)

    def test_wrong_reason_in_matching_xml(self):
        directory = self.data / "failure"
        tree = ET.parse(directory / "studio.xml")
        tree.find("./testcase/failure").text = "FAIL simulation or check failure"
        for name in ("cli.xml", "studio.xml"):
            tree.write(directory / name, encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "failure: JUnit failure reason or first issue"):
            check_exports(self.data)

    def test_ambiguous_first_issue(self):
        directory = self.data / "failure"
        raw = (directory / "studio.json").read_bytes().replace(b"{", b'{"first_issue":null,', 1)
        for name in ("cli.json", "studio.json"):
            (directory / name).write_bytes(raw)
        with self.assertRaisesRegex(ValueError, "failure: duplicate JSON field"):
            check_exports(self.data)

    def test_wrong_raw_sidecar(self):
        shutil.copyfile(self.data / "quick/input.log.provenance.json", self.data / "mismatch/manual.json")
        with self.assertRaisesRegex(ValueError, "mismatch: different sidecar bytes"):
            check_exports(self.data)

    def test_replaced_raw_log(self):
        shutil.copyfile(self.data / "quick/input.log", self.data / "failure/input.log")
        with self.assertRaisesRegex(ValueError, "failure: different source log"):
            check_exports(self.data)

    def test_missing_json(self):
        (self.data / "quick/studio.json").unlink()
        with self.assertRaisesRegex(ValueError, "quick:"):
            check_exports(self.data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", nargs="?", type=Path)
    parser.add_argument("--evidence", type=Path)
    options = parser.parse_args()
    EVIDENCE = options.evidence or options.directory or EVIDENCE
    unittest.main(argv=[sys.argv[0]], verbosity=2)
