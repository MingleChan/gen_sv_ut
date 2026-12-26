"""Independent positive and negative checks for the FAULT lab and its verdicts."""
import contextlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import fault_lab as lab


class FaultTests(unittest.TestCase):
    def test_t01_direct_vvp(self):
        with tempfile.TemporaryDirectory(prefix="fault direct ") as tmp:
            subprocess.run(["iverilog", "-g2012", "-s", "fault_tb", "-o", "test.vvp",
                            lab.RTL, lab.TB], cwd=tmp, check=True, timeout=15)
            for options, rc, marker in (
                ([], 0, "FAULT_SUMMARY burst 16 9 5 0 5 5 10 0"),
                (["+CASE=reset"], 0, "FAULT_SUMMARY reset 16 7 3 1 2 2 4 0"),
                (["+CASE=empty"], 1, "FAULT_EVENT 4 NO_INPUT"),
                (["+CASE=carry", "+NO_CHECKS"], 1, "FAULT_EVENT 4 UNCHECKED"),
                (["+CASE=bad"], 1, "Unsupported CASE=bad"),
            ):
                with self.subTest(options=options):
                    run = subprocess.run(["vvp", "test.vvp", *options], cwd=tmp, text=True,
                                         capture_output=True, timeout=15)
                    self.assertEqual(run.returncode, rc, run)
                    self.assertIn(marker, run.stdout)
                    self.assertEqual("FAULT_ORACLE_REJECT" in run.stdout, "FAULT_EVENT" in marker)

    def test_t02_isolation_and_anchors(self):
        source = lab.RTL.read_text(encoding="utf8")
        self.assertEqual(lab.mutate(source, "clean"), source)
        for name, edits in lab.PATCHES.items():
            if not edits:
                continue
            self.assertNotEqual(lab.mutate(source, name), source)
            for anchor, _ in edits:
                with self.subTest(mutation=name, anchor=anchor):
                    for invalid in (source.replace(anchor, ""), source + anchor):
                        with self.assertRaises(ValueError):
                            lab.mutate(invalid, name)
        self.assertEqual(lab.RTL.read_text(encoding="utf8"), source)

    def test_t02_matrix_and_snapshots(self):
        original = lab.RTL.read_bytes()
        with tempfile.TemporaryDirectory(prefix="fault matrix ") as tmp:
            run = subprocess.run([sys.executable, "-B", lab.__file__], cwd=tmp,
                                 env={**os.environ, "TMPDIR": tmp}, capture_output=True,
                                 text=True, timeout=120)
            self.assertEqual(list(Path(tmp).iterdir()), [])
        self.assertEqual(lab.RTL.read_bytes(), original)
        report = json.loads(run.stdout)
        self.assertEqual(run.returncode, 0, [r for r in report["cases"] if "error" in r][:1])
        self.assertTrue(report["ok"])
        self.assertEqual(report["counts"], dict(PASS=21, DETECTED=42, MISSED=0, FAIL=0, ERROR=0))
        self.assertEqual(len(report["cases"]), 63)
        for w in (1, 16, 33):
            rows = {r["name"]: r for r in report["cases"] if r["width"] == w}
            self.assertEqual(len(rows), 21)
            self.assertEqual({n for n, r in rows.items() if r["status"] == "PASS"},
                             {"baseline", "overflow", "zero_operands", "xor", "reset",
                              "xor_control", "idle_control"})
            for row in rows.values():
                self.assertEqual(row["expected"], row["observed"])
            low = "0" * w
            for name, bits in (("carry_loss", "10" + low), ("x_valid", "x1" + low),
                               ("x_carry", "1x" + low), ("x_result", "11" + "x" * w),
                               ("z_result", "11" + "z" * w)):
                self.assertEqual(rows[name]["samples"], [dict(expected="11" + low, actual=bits)])
            self.assertEqual(rows["late"]["observed"]["events"], ["2:MISSING_VALID", "3:EXTRA_VALID"])
            self.assertEqual(rows["burst_loss"]["observed"]["events"], ["2:CARRY", "5:CARRY"])
            self.assertEqual(rows["masked_loss"]["observed"]["fields"], 1)
            self.assertEqual(rows["reset"]["observed"]["flushed"], 1)

    def run_subset(self, cases):
        out = io.StringIO()
        with patch.object(lab, "CASES", cases), patch.object(lab, "WIDTHS", (16,)), \
                contextlib.redirect_stdout(out):
            rc = lab.main()
        report = json.loads(out.getvalue())
        self.assertEqual(rc, report["exit_code"])
        self.assertEqual(rc == 0, report["ok"])
        return rc, [row["status"] for row in report["cases"]]

    def test_t03_miss_wrong_reason_and_false_alarm(self):
        # Run real RTL. Deliberately withhold the mutation, then mislabel it,
        # then expect a corrupted output to pass. Each must fail acceptance.
        cases = [lab.Case("miss", "carry", "clean", ("2:CARRY",)),
                 lab.Case("wrong", "carry", "flip_result", ("2:CARRY",)),
                 lab.Case("false_pass", "carry", "carry_loss"),
                 lab.Case("wrong_cycle", "carry", "carry_loss", ("3:CARRY",)),
                 lab.Case("wrong_budget", "carry", fields=0)]
        self.assertEqual(self.run_subset(cases), (1, ["MISSED", "FAIL", "FAIL", "FAIL", "FAIL"]))

    def test_t03_bad_transcript(self):
        summary = "FAULT_SUMMARY carry 1 4 1 0 1 1 2 1\n"
        event = "FAULT_EVENT 2 CARRY 110 100\n"
        reject = "FATAL: fault_tb.sv:42: FAULT_ORACLE_REJECT\n"
        good = event + summary + reject
        for log, rc in (("", 0), (event, 1), (good, 0), (good, -9), (good, 2),
                        (summary + reject, 1), (event + summary, 1), (good + summary, 1),
                        (good.replace("carry 1", "xor 1"), 1), (good.replace("110", "11"), 1),
                        (good + "ERROR: unrelated\n", 1), (good.replace("REJECT", "OTHER"), 1)):
            with self.subTest(log=log, rc=rc), self.assertRaises(ValueError):
                lab.parse_run(log, rc, "carry", 1)

    def test_t03_missing_tools_and_compile_error(self):
        cases = [lab.Case("carry_loss", "carry", "carry_loss", ("2:CARRY",))]
        with tempfile.TemporaryDirectory() as tmp:
            with patch.dict(os.environ, PATH=tmp):
                self.assertEqual(self.run_subset(cases), (2, ["ERROR"]))
            broken = Path(tmp) / lab.RTL.name
            broken.write_bytes(lab.RTL.read_bytes() + b"\ninvalid syntax\n")
            with patch.object(lab, "RTL", broken):
                self.assertEqual(self.run_subset(cases), (2, ["ERROR"]))
        with patch.object(subprocess, "run", side_effect=subprocess.TimeoutExpired("iverilog", 15)):
            self.assertEqual(self.run_subset(cases), (2, ["ERROR"]))


if __name__ == "__main__":
    unittest.main()
