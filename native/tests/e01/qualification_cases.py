#!/usr/bin/env python3
"""Regression tests for §2.1-§2.3 qualification provenance, truncated quick logs, regress accounting, and JUnit metadata."""
import hashlib
import html.parser
import json
import os
import re
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

CLI = Path(sys.argv[1]).resolve()

class HtmlJudgments(html.parser.HTMLParser):
    def __init__(self, text):
        super().__init__()
        self.rows = []
        self.feed(text)
    def handle_starttag(self, tag, attrs):
        d = dict(attrs)
        if tag == "tr" and "data-judgment" in d:
            self.rows.append(json.loads(d["data-judgment"]))

def run(argv, cwd, env=None):
    return subprocess.run(argv, cwd=cwd, env=env, text=True, capture_output=True, timeout=20)

def junit_props(xml_text):
    root = ET.fromstring(xml_text)
    return root, {p.attrib["name"]: p.attrib["value"] for p in root.findall("properties/property")}

QUICK_LOG = "\n".join([
    "[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1",
    "[SVUT_OBLIGATION_V1] CH=quick BEAT=0 FIELD=result_o REQUIRED=12 CHECKED=12 MISSED=0 UNKNOWN=0 DIFF=0 UNREACHED=0 WAIVED=0 MASK=1fff REASON=-",
    "[SVUT_OBLIGATIONS_END_V1] COUNT=1",
    "[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1",
    "[TB_TOP] SIMULATION PASS",
]) + "\n"

FORMAL_LOG = "\n".join([
    "[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0",
    "[SVUT_FIELDS_END_V1] COUNT=1",
    "[TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 100",
]) + "\n"

FAIL_LOG = "\n".join([
    "[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=1",
    "[SVUT_FIELDS_END_V1] COUNT=1",
    "[TB_TOP] SIMULATION FAIL  |  DUT: demo_alu  |  TIME: 100",
]) + "\n"

with tempfile.TemporaryDirectory(prefix="svut-e01-qual-") as td:
    w = Path(td)
    # 1. Detached formal log without --qualification keeps A04 COMPLETE/rc=0 but formal_pass=False (LIMITED).
    formal = w / "formal.log"
    formal.write_text(FORMAL_LOG, encoding="utf8")
    p_unbound = run([CLI, "audit", formal, "--json"], w)
    assert p_unbound.returncode == 0, p_unbound
    j_unbound = json.loads(p_unbound.stdout)["judgment"]
    assert j_unbound["audit"] == "COMPLETE" and j_unbound["qualification"] == "LIMITED" and not j_unbound["formal_pass"], j_unbound

    # Explicit trusted FULL still achieves formal_pass=True and exposes JUnit properties.
    p_full = run([CLI, "audit", formal, "--json", "--qualification", "FULL"], w)
    assert p_full.returncode == 0
    j_full = json.loads(p_full.stdout)["judgment"]
    assert j_full["formal_pass"] is True and j_full["qualification"] == "FULL", j_full
    p_junit = run([CLI, "audit", formal, "--junit", "--qualification", "FULL"], w)
    assert p_junit.returncode == 0
    root, props = junit_props(p_junit.stdout)
    assert root.attrib["failures"] == "0"
    assert props["execution"] == "SUCCESS" and props["audit"] == "COMPLETE" and props["qualification"] == "FULL"
    assert props["staleness"] == "CURRENT" and props["formal_pass"] == "true" and props["status"] == "PASS", props

    # 2. Truncated quick log (line 1 deleted) is rejected as INVALID across CLI, JUnit, regress, and HTML.
    orig = w / "orig.log"
    short = w / "short.log"
    orig.write_text(QUICK_LOG, encoding="utf8")
    short.write_text("\n".join(QUICK_LOG.splitlines()[1:]) + "\n", encoding="utf8")

    p_orig_json = run([CLI, "audit", orig, "--json", "--qualification", "FULL"], w)
    assert p_orig_json.returncode == 0
    j_orig = json.loads(p_orig_json.stdout)["judgment"]
    assert j_orig["qualification"] == "LIMITED" and j_orig["smoke_pass"] is True and j_orig["formal_pass"] is False, j_orig

    p_orig_junit = run([CLI, "audit", orig, "--junit", "--qualification", "FULL"], w)
    assert p_orig_junit.returncode == 0
    _, orig_props = junit_props(p_orig_junit.stdout)
    assert orig_props["qualification"] == "LIMITED" and orig_props["formal_pass"] == "false" and orig_props["smoke_pass"] == "true", orig_props

    p_short_json = run([CLI, "audit", short, "--json", "--qualification", "FULL"], w)
    assert p_short_json.returncode == 1
    j_short = json.loads(p_short_json.stdout)["judgment"]
    assert j_short["audit"] == "INVALID" and j_short["formal_pass"] is False and j_short["status"] == "ERROR", j_short

    # 3. Provenance sidecar verification: valid LIMITED caps FULL, mismatched digest or forged FULL => INVALID.
    prov_ok = w / "verilator.provenance.json"
    prov_ok.write_text(json.dumps({
        "schema": "svut.backend.provenance.v1",
        "backend": {"name": "verilator", "version": "5.054", "flags": ["--binary", "--timing", "--assert", "-Wno-fatal", "-CFLAGS", "-std=c++20", "-j", "1"]},
        "qualification": "LIMITED", "smoke": False,
        "log_sha256": hashlib.sha256(formal.read_bytes()).hexdigest(),
    }), encoding="utf8")
    p_capped = run([CLI, "audit", formal, "--json", "--qualification", "FULL", "--provenance", prov_ok], w)
    assert p_capped.returncode == 0
    j_capped = json.loads(p_capped.stdout)["judgment"]
    assert j_capped["qualification"] == "LIMITED" and j_capped["formal_pass"] is False, j_capped

    prov_bad_digest = w / "bad_digest.provenance.json"
    prov_bad_digest.write_text(json.dumps({
        "schema": "svut.backend.provenance.v1",
        "backend": {"name": "verilator", "version": "5.054", "flags": ["--binary", "--timing", "--assert", "-Wno-fatal", "-CFLAGS", "-std=c++20", "-j", "1"]},
        "qualification": "LIMITED", "smoke": False,
        "log_sha256": "0" * 64,
    }), encoding="utf8")
    p_bad_d = run([CLI, "audit", formal, "--json", "--provenance", prov_bad_digest], w)
    assert p_bad_d.returncode == 1 and json.loads(p_bad_d.stdout)["verdict"] == "INVALID"

    prov_forged = w / "forged.provenance.json"
    prov_forged.write_text(json.dumps({
        "schema": "svut.backend.provenance.v1",
        "backend": {"name": "icarus", "version": "12.0", "flags": ["-g2012", "-grelative-include"]},
        "qualification": "FULL", "smoke": False,
        "log_sha256": hashlib.sha256(formal.read_bytes()).hexdigest(),
    }), encoding="utf8")
    p_forged = run([CLI, "audit", formal, "--json", "--qualification", "FULL", "--provenance", prov_forged], w)
    assert p_forged.returncode == 1 and json.loads(p_forged.stdout)["verdict"] == "INVALID"

    # 4. Regression exit code and sum-to-Total breakdown across 4 scenarios:
    # (a) single smoke log under formal request -> rc=1, SMOKE_PASS=1, PASS=0
    # (b) single smoke log under explicit SVUT_SMOKE=1 -> rc=0, SMOKE_PASS=1
    # (c) truncated quick log under formal request -> rc=1, ERROR=1, HTML formal_pass=false
    # (d) mixed formal + smoke, stale, and fail cases
    copy_make = w / "copy-make"
    copy_make.write_text(
        "#!/bin/sh\n"
        "for v in \"$@\"; do case \"$v\" in TC=*) tc=${v#TC=};; SEED=*) seed=${v#SEED=};; LOG_DIR=*) dir=${v#LOG_DIR=};; esac; done\n"
        "cp \"$SRC_DIR/${tc}.log\" \"$dir/sim_${tc}_${seed}.log\"\n",
        encoding="utf8",
    )
    copy_make.chmod(0o755)
    src_dir = w / "srcs"
    src_dir.mkdir()
    (src_dir / "smokeA.log").write_text(QUICK_LOG, encoding="utf8")
    (src_dir / "shortA.log").write_text("\n".join(QUICK_LOG.splitlines()[1:]) + "\n", encoding="utf8")
    (src_dir / "formalA.log").write_text(FORMAL_LOG, encoding="utf8")
    (src_dir / "failA.log").write_text(FAIL_LOG, encoding="utf8")

    def run_regress(name, cases, env_extra=None):
        ld = w / name
        env = {**os.environ, "SRC_DIR": str(src_dir), **(env_extra or {})}
        r = run([CLI, "uvs", "regress", copy_make, ld, "demo_alu", "1", cases, "9", "0", "0", "100", "TEST_FAIL"], w, env)
        rep = run([CLI, "uvs", "report", ld], w, env)
        assert rep.returncode == 0, rep
        summary = (ld / "regress_summary.log").read_text(encoding="utf8")
        m_full = re.search(
            r"Total=(\d+), PASS=(\d+), SMOKE_PASS=(\d+), UNCHECKED=(\d+), FAIL=(\d+), ERROR=(\d+), TIMEOUT=(\d+)",
            summary,
        )
        m_compact = re.search(r"Total=(\d+), PASS=(\d+), FAIL=(\d+)\s*$", summary)
        if m_full:
            g = [int(x) for x in m_full.groups()]
            counts = dict(zip(["Total", "PASS", "SMOKE_PASS", "UNCHECKED", "FAIL", "ERROR", "TIMEOUT"], g))
            assert counts["Total"] == sum(g[1:]), (counts, summary)
        else:
            assert m_compact, summary
            t, p, f = [int(x) for x in m_compact.groups()]
            assert t == p + f, (t, p, f, summary)
            counts = {"Total": t, "PASS": p, "SMOKE_PASS": 0, "UNCHECKED": 0, "FAIL": f, "ERROR": summary.count(" : ERROR"), "TIMEOUT": summary.count(" : TIMEOUT")}
        rows = HtmlJudgments((ld / "report.html").read_text(encoding="utf8")).rows
        return r.returncode, counts, rows

    # (a) Formal regression receiving smoke log must exit non-zero!
    rc, counts, rows = run_regress("reg_formal_smoke", "smokeA")
    assert rc == 1 and counts["SMOKE_PASS"] == 1 and counts["PASS"] == 0 and not rows[0]["formal_pass"], (rc, counts, rows)

    # (b) Explicitly requested smoke regression exits 0 and reports SMOKE_PASS=1.
    rc, counts, rows = run_regress("reg_explicit_smoke", "smokeA", {"SVUT_SMOKE": "1", "SVUT_QUALIFICATION": "LIMITED"})
    assert rc == 0 and counts["SMOKE_PASS"] == 1 and counts["PASS"] == 0 and rows[0]["smoke_pass"], (rc, counts, rows)

    # (c) Truncated quick log is rejected as ERROR/INVALID in regress and HTML.
    rc, counts, rows = run_regress("reg_short", "shortA")
    assert rc == 1 and counts["ERROR"] == 1 and rows[0]["audit"] == "INVALID" and not rows[0]["formal_pass"], (rc, counts, rows)

    # (d) Mixed formal + smoke under formal request -> rc=1; under explicit smoke -> rc=0; stale + fail -> rc=1.
    rc, counts, _ = run_regress("reg_mixed_formal", "formalA smokeA")
    assert rc == 1 and counts["PASS"] == 1 and counts["SMOKE_PASS"] == 1, (rc, counts)
    rc, counts, _ = run_regress("reg_mixed_smoke", "formalA smokeA", {"SVUT_SMOKE": "1"})
    assert rc == 0 and counts["SMOKE_PASS"] == 2 and counts["PASS"] == 0, (rc, counts)
    rc, counts, _ = run_regress("reg_stale_fail", "formalA failA", {"SVUT_STALE_REASON": "rtl changed"})
    assert rc == 1 and counts["UNCHECKED"] == 1 and counts["FAIL"] == 1, (rc, counts)

print("qualification provenance, truncated marker, regress accounting, and JUnit metadata: PASS")
