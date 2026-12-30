"""Negative evidence tests for the isolated ON03 policy reruns."""
import gzip
from pathlib import Path
from shutil import copytree
from tempfile import TemporaryDirectory
import unittest

from check_policy_guest import DEFAULT, verify


class Check(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "copy"
        copytree(DEFAULT, self.root)

    def test_complete(self):
        report = verify(self.root)
        self.assertEqual(len(report["seconds"]), 2)
        self.assertEqual(report["commercial"], "BLOCKED")
        self.assertEqual(report["site_positive"], "BLOCKED")

    def test_missing_case(self):
        log = self.root / "final/serial.log.gz"
        raw = gzip.decompress(log.read_bytes())
        log.write_bytes(gzip.compress(raw.replace(b"DENIED foreign-owned registry inode",
                                                 b"SKIP foreign-owner inode case")))
        with self.assertRaisesRegex(ValueError, "incomplete guest"):
            verify(self.root)

    def test_mismatched_junit(self):
        user = self.root / "final/user.xml"
        user.write_bytes((user.parent / "results.xml").read_bytes())
        with self.assertRaisesRegex(ValueError, "JUnit changed"):
            verify(self.root)

    def test_other_cli(self):
        names = self.root / "host-binaries.sha256"
        rows = names.read_text().splitlines()
        rows[0] = "1" * 64 + rows[0][64:]
        names.write_text("\n".join(rows) + "\n")
        with self.assertRaisesRegex(ValueError, "build mismatch"):
            verify(self.root)

    def test_mapped_regression_must_fail(self):
        log = self.root / "final/serial.log.gz"
        raw = gzip.decompress(log.read_bytes())
        log.write_bytes(gzip.compress(raw.replace(b"mapped-explicit-allow-regress rc 1",
                                                 b"mapped-explicit-allow-regress rc 0")))
        with self.assertRaisesRegex(ValueError, "mapped-explicit-allow"):
            verify(self.root)


if __name__ == "__main__":
    unittest.main()
