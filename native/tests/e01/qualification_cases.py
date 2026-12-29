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

    # Explicit FULL is a human request, not protected actual authority.
    # The old test accepted this writable detached log as a false signoff.
    p_full = run([CLI, "audit", formal, "--json", "--qualification", "FULL"], w)
    assert p_full.returncode == 0
    j_full = json.loads(p_full.stdout)["judgment"]
    assert j_full["audit"] == "COMPLETE" and not j_full["formal_pass"] and j_full["qualification"] == "LIMITED", j_full
    assert j_full["qualification_request"]=="FULL" and j_full["qualification_basis"] and j_full["status"]=="UNCHECKED",j_full
    markerless=run([CLI,"audit",formal,"--json","--qualification","FULL","--smoke"],w)
    denied=json.loads(markerless.stdout)["judgment"]
    assert markerless.returncode==0 and denied["audit"]=="COMPLETE" and denied["status"]=="UNCHECKED" and not denied["smoke_pass"] and not denied["formal_pass"] and "SMOKE requires" in denied["qualification_basis"],denied
    p_junit = run([CLI, "audit", formal, "--junit", "--qualification", "FULL"], w)
    assert p_junit.returncode == 0
    root, props = junit_props(p_junit.stdout)
    assert root.attrib["failures"] == "0"
    assert props["execution"] == "SUCCESS" and props["audit"] == "COMPLETE" and props["qualification"] == "LIMITED"
    assert props["qualification_request"]=="FULL" and props["qualification_basis"]
    assert props["staleness"] == "CURRENT" and props["formal_pass"] == "false" and props["status"] == "UNCHECKED", props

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

    # A start marker alone or a closed marker preceding the actual obligation
    # block is not a genuine completed lightweight receipt. Preserve the old
    # truncated-start negative above and test both opposite omissions.
    for name,lines in (("missing-end",QUICK_LOG.splitlines()[:3]+QUICK_LOG.splitlines()[4:]),
                       ("early-end",[QUICK_LOG.splitlines()[0],QUICK_LOG.splitlines()[3],*QUICK_LOG.splitlines()[1:3],QUICK_LOG.splitlines()[4]])):
        candidate=w/(name+".log");candidate.write_text("\n".join(lines)+"\n")
        response=run([CLI,"audit",candidate,"--json","--smoke"],w)
        j=json.loads(response.stdout)["judgment"]
        assert response.returncode==1 and j["audit"]=="INVALID" and not j["smoke_pass"] and not j["formal_pass"],j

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
    # (b) inherited SVUT_SMOKE=1 remains strict; --policy allow-smoke -> rc=0, SMOKE_PASS=1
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

    def run_regress(name, cases, env_extra=None, policy=None):
        ld = w / name
        env = {**{k:v for k,v in os.environ.items() if k not in
                   {"SVUT_REGRESS_POLICY","SVUT_SMOKE","SVUT_QUALIFICATION","SVUT_STALE_REASON"}},
               "SRC_DIR": str(src_dir), **(env_extra or {})}
        command = [CLI, "uvs", "regress", copy_make, ld, "demo_alu", "1", cases, "9", "0", "0", "100", "TEST_FAIL"]
        if policy is not None:
            command += ["--policy",policy]
        r = run(command, w, env)
        rep = run([CLI, "uvs", "report", ld], w, env)
        assert rep.returncode == 0, rep
        summary = (ld / "regress_summary.log").read_text(encoding="utf8")
        m_full = re.search(
            r"Total=(\d+), PASS=(\d+), SMOKE_PASS=(\d+), UNCHECKED=(\d+), FAIL=(\d+), ERROR=(\d+), TIMEOUT=(\d+)",
            summary,
        )
        assert m_full, summary
        g = [int(x) for x in m_full.groups()]
        counts = dict(zip(["Total", "PASS", "SMOKE_PASS", "UNCHECKED", "FAIL", "ERROR", "TIMEOUT"], g))
        assert counts["Total"] == sum(g[1:]), (counts, summary)
        receipt = json.loads((ld / "regress_policy.json").read_text())
        assert receipt["policy"] == (policy or "strict"), receipt
        assert receipt["accepted"] is (r.returncode==0), receipt
        assert receipt["counts"] == {"TOTAL":counts["Total"],**{k:v for k,v in counts.items() if k!="Total"}},receipt
        rows = HtmlJudgments((ld / "report.html").read_text(encoding="utf8")).rows
        return r.returncode, counts, rows

    # (a) Formal regression receiving smoke log must exit non-zero!
    rc, counts, rows = run_regress("reg_formal_smoke", "smokeA")
    assert rc == 1 and counts["SMOKE_PASS"] == 1 and counts["PASS"] == 0 and not rows[0]["formal_pass"], (rc, counts, rows)

    # (b) Explicitly requested smoke regression exits 0 and reports SMOKE_PASS=1.
    ambient={"SVUT_SMOKE": "1", "SVUT_QUALIFICATION": "LIMITED"}
    rc, counts, rows = run_regress("reg_inherited_smoke", "smokeA", ambient)
    assert rc == 1 and counts["SMOKE_PASS"] == 1 and counts["PASS"] == 0 and rows[0]["smoke_pass"], (rc, counts, rows)
    strict_rows=rows
    rc, counts, rows = run_regress("reg_explicit_smoke", "smokeA", ambient, "allow-smoke")
    assert rc == 0 and counts["SMOKE_PASS"] == 1 and counts["PASS"] == 0 and rows[0]["smoke_pass"] and rows==strict_rows, (rc, counts, rows)
    rc, counts, rows = run_regress("reg_default_after_allow", "smokeA", ambient)
    assert rc == 1 and counts["SMOKE_PASS"] == 1 and counts["PASS"]==0 and rows==strict_rows,(rc,counts,rows)

    # (c) Truncated quick log is rejected as ERROR/INVALID in regress and HTML.
    rc, counts, rows = run_regress("reg_short", "shortA")
    assert rc == 1 and counts["ERROR"] == 1 and rows[0]["audit"] == "INVALID" and not rows[0]["formal_pass"], (rc, counts, rows)

    # (d) The old synthetic "formalA" is markerless, writable and never
    # site-authorized. Preserve its complete comparison audit, but neither
    # strict nor explicit allow-smoke may count it as formal/smoke success.
    rc, counts, rows = run_regress("reg_mixed_formal", "formalA smokeA")
    assert rc==1 and counts["PASS"]==0 and counts["UNCHECKED"]==1 and counts["SMOKE_PASS"]==1,(rc,counts)
    assert rows[0]["audit"]=="COMPLETE" and rows[0]["status"]=="UNCHECKED" and not rows[0]["formal_pass"]
    rc, counts, rows = run_regress("reg_mixed_smoke", "formalA smokeA", {"SVUT_SMOKE": "1"}, "allow-smoke")
    assert rc==1 and counts["SMOKE_PASS"]==1 and counts["UNCHECKED"]==1 and counts["PASS"]==0,(rc,counts)
    assert rows[0]["audit"]=="COMPLETE" and not rows[0]["smoke_pass"] and rows[1]["smoke_pass"]
    rc, counts, _ = run_regress("reg_stale_fail", "formalA failA", {"SVUT_STALE_REASON": "rtl changed"})
    assert rc == 1 and counts["UNCHECKED"] == 1 and counts["FAIL"] == 1, (rc, counts)

print("qualification provenance, truncated marker, regress accounting, and JUnit metadata: PASS")
