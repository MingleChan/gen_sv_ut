#!/usr/bin/env python3
"""Harness tests only. No SVUT acceptance is inferred."""
import tempfile
from pathlib import Path
from unittest import TestCase, main
import json
from reconcile_ctest import reconcile

class Check(TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.i, self.j, self.x = [Path(d.name)/x for x in ('inventory','discovery','results')]
        self.i.write_text("REGISTERED studio a\nREGISTERED native b\nNOT_REGISTERED external: no license\n")
        self.j.write_text(json.dumps(dict(kind="ctestInfo", version={"major":1}, tests=[{"name":"a"},{"name":"b"}])))
    def combine(self, xml):
        self.x.write_text("<testsuite>"+xml+"</testsuite>")
        return reconcile(self.i, self.j, self.x)
    def test_empty(self):
        self.assertEqual(self.combine("")["totals"], {"NOT_RUN":2})
    def test_subset_missing(self):
        self.assertEqual(self.combine('<testcase name="b" status="run"/>')["totals"], {"PASS":1,"NOT_RUN":1})
    def test_bad_evidence(self):
        for case in ['<testcase name="a"/>','<testcase name="a" status="other"/>','<testcase name="alien" status="run"/>','<testcase name="a" status="run"/>'*2]:
            with self.subTest(case=case), self.assertRaises(ValueError): self.combine(case)
    def test_fail_skip_override_run(self):
        v=self.combine('<testcase name="a" status="run"><failure/></testcase><testcase name="b" status="run"><skipped/></testcase>')
        self.assertEqual(v["totals"], {"FAIL":1,"SKIPPED":1})
    def test_all(self):
        data=self.combine('<testcase name="a" status="run"/><testcase name="b" status="run"/>')
        self.assertEqual(data["totals"], {"PASS":2})
        self.assertIn("external",data["omitted"])
    def test_missing_inventory_name(self):
        self.i.write_text("REGISTERED studio a\n")
        with self.assertRaises(ValueError):self.combine("")
if __name__=="__main__":main()
