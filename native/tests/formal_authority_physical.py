"""E01/E04 trust negative: actual Icarus trace cannot acquire formal authority.

Run with: python3 -B native/tests/formal_authority_physical.py SVUT IVERILOG VVP EVIDENCE_DIR
Produces raw simulation evidence even on the expected-red baseline. No mock
simulation, no test-only authorization flag, no modification of /etc or other
site policy. A root-controlled provider positive is a separate trust test.
"""
import html.parser
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from hashlib import sha256

CLI, IV, VVP = [Path(x).resolve() for x in sys.argv[1:4]]
EVIDENCE = Path(sys.argv[4]).resolve()
EVIDENCE.mkdir(parents=True, exist_ok=True)
assert all(p.is_file() for p in (CLI, IV, VVP))
BASE_ENV = {k:v for k,v in os.environ.items() if k not in {
    "SVUT_QUALIFICATION", "SVUT_SMOKE", "SVUT_STALE_REASON",
    "SVUT_EVENT_RUN", "SVUT_RUN_EVENTS", "SVUT_TRIAGE_CONTEXT"}}
FAILURES = []
OBSERVATIONS = []

def run(name, args, cwd, extra=None):
    p = subprocess.run([str(x) for x in args], cwd=cwd, env={**BASE_ENV, **(extra or {})},
                       capture_output=True, timeout=120)
    (EVIDENCE/f"{name}.stdout").write_bytes(p.stdout)
    (EVIDENCE/f"{name}.stderr").write_bytes(p.stderr)
    (EVIDENCE/f"{name}.command.json").write_text(json.dumps(
        {"argv":[str(x) for x in args],"cwd":str(cwd),"returncode":p.returncode},ensure_ascii=False,indent=2)+"\n")
    return p

def no_formal(name, judgment):
    observed = {k:judgment.get(k) for k in
                ("execution","audit","qualification","status","formal_pass","smoke_pass","reason")}
    OBSERVATIONS.append({"case":name, **observed})
    if judgment.get("formal_pass") is not False or judgment.get("status") == "PASS":
        FAILURES.append(name+": untrusted formal PASS")

def audit(name, log, cwd, *args):
    p=run(name,[CLI,"audit",log,"--json",*args],cwd)
    obj=json.loads(p.stdout)
    no_formal(name,obj["judgment"])
    return obj

class Rows(html.parser.HTMLParser):
    def __init__(self, html):
        super().__init__()
        self.rows=[]
        self.feed(html)
    def handle_starttag(self,tag,attrs):
        attrs=dict(attrs)
        if tag=="tr" and "data-judgment" in attrs:
            self.rows.append(json.loads(attrs["data-judgment"]))

def copy_evidence(src, name):
    dest=EVIDENCE/name
    dest.mkdir(exist_ok=True)
    for f in src.iterdir():
        if f.is_file() and (f.suffix in {".vcd",".log",".json",".html"} or f.name=="transcript"):
            shutil.copyfile(f,dest/f.name)

with tempfile.TemporaryDirectory(prefix="svut-e01-authority-") as tmp:
    root=Path(tmp)
    sample=root/"blueprint"
    for name, cmd in [
        ("blueprint-create", [CLI,"blueprint","generate","alu-pipeline",sample,"--variant","normal"]),
        ("blueprint-preview", [CLI,"blueprint","preview",sample]),
        ("blueprint-run",[CLI,"blueprint","run",sample,"--iverilog",IV,"--vvp",VVP])]:
        proc=run(name,cmd,root)
        assert proc.returncode==0,(name,proc.stderr)
    result=json.loads(proc.stdout)
    j=result["backend_result"]["judgment"]
    assert j["status"]=="SMOKE_PASS" and j["smoke_pass"] and not j["formal_pass"]
    assert result["formal_signoff"] is False
    report=sample/Path(result["report"]).parent
    original=report/"simulation.log"
    original_bytes=original.read_bytes()
    assert (report/"quick.vcd").stat().st_size>0
    copy_evidence(report,"actual-light-run")
    audit("intact-explicit-full",original,root,"--qualification","FULL")

    # Strip only the two qualification display lines on a detached copy.
    markers=(b"[SVUT_BACKEND_V1]",b"[SVUT_BACKEND_END_V1]")
    lines=original_bytes.splitlines(keepends=True)
    kept=[line for line in lines if not line.startswith(markers)]
    assert len(lines)-len(kept)==2
    detached=root/"detached-no-markers.log"
    detached.write_bytes(b"".join(kept))
    shutil.copyfile(detached,EVIDENCE/"detached-no-markers.log")
    assert not detached.with_suffix(".log.provenance.json").exists()
    audit("detached-default",detached,root)
    audit("detached-explicit-full",detached,root,"--qualification","FULL")
    audit("detached-bound-full",detached,root,"--project",sample/"project","--qualification","FULL")

    # Actual generated RTL and independent golden; execute a distinct real
    # compiled variant that merely omits qualification display statements.
    # Its expected/actual logic, obligations and physical DUT remain unchanged.
    dut=sample/"source/dut.sv"
    oracle=sample/"reference/golden-light.sv"
    old=oracle.read_bytes()
    omit=(b'$display("[SVUT_BACKEND_V1]',b'$display("[SVUT_BACKEND_END_V1]')
    rows=old.splitlines(keepends=True)
    kept=[row for row in rows if not row.startswith(omit)]
    assert len(rows)-len(kept)==2
    bench=root/"markerless.sv";bench.write_bytes(b"".join(kept))
    physical=root/"physical"
    physical.mkdir()
    cc=run("actual-compile",[IV,"-g2012","-grelative-include","-s","svut_quick_top","-o",physical/"probe.vvp",dut,bench],physical)
    assert cc.returncode==0,cc.stderr
    actual=run("actual-sim",[VVP,physical/"probe.vvp"],physical)
    assert actual.returncode==0 and (physical/"quick.vcd").stat().st_size>0
    assert b"REQUIRED=12 CHECKED=12 MISSED=0 UNKNOWN=0 DIFF=0" in actual.stdout
    assert actual.stdout.count(b"REQUIRED=12 CHECKED=12")==2
    assert not any(m in actual.stdout for m in markers)
    for f,name in [(dut,"dut.sv"),(oracle,"actual-golden.sv"),(bench,"markerless.sv"),
                   (physical/"quick.vcd","markerless.vcd")]:
        shutil.copyfile(f,EVIDENCE/name)

    # Use an actual make target to compile and launch the physical DUT under
    # the production regression entry. Never use a fake make/log-copy stub.
    replay=root/"replay";replay.mkdir()
    makefile=replay/"Makefile"
    makefile.write_text(
        '.PHONY: sim\nsim:\n\tmkdir -p "$(LOG_DIR)"\n'
        '\t"$(TEST_CC)" -g2012 -grelative-include -s svut_quick_top -o "$(LOG_DIR)/sim_$(TC)_$(SEED).vvp" "$(TEST_SRC)" "$(TEST_BENCH)"\n'
        '\tcd "$(LOG_DIR)" && "$(TEST_VVP)" "sim_$(TC)_$(SEED).vvp" > "sim_$(TC)_$(SEED).log"\n')
    wrapper=replay/"physical-make"
    wrapper.write_text('#!/bin/sh\nexec make -f "'+str(makefile)+'" "$@"\n')
    wrapper.chmod(0o755)
    shutil.copyfile(makefile,EVIDENCE/"physical.Makefile")
    ext=dict(TEST_CC=str(IV),TEST_VVP=str(VVP),TEST_SRC=str(dut),TEST_BENCH=str(bench))

    def regress(name, launchcwd, extra):
        dest=root/name
        p=run(name,[CLI,"uvs","regress",wrapper,dest,"blueprint_pipeline_alu","1","tc_probe","00042",
                    "0","0","12","TEST_FAIL"],launchcwd,{**ext,**extra})
        if p.returncode==0:
            FAILURES.append(name+": unauthorized strict regression exited zero")
        proof=dest/"judgment_tc_probe_00042.json"
        raw=dest/"sim_tc_probe_00042.log"
        if proof.is_file():
            j=json.loads(proof.read_bytes())["original_result"]
            no_formal(name,j)
            assert raw.is_file() and b"REQUIRED=12 CHECKED=12" in raw.read_bytes()
            assert not any(m in raw.read_bytes() for m in markers)
            assert (dest/"quick.vcd").stat().st_size>0
            rp=run(name+"-report",[CLI,"uvs","report",dest],launchcwd)
            assert rp.returncode==0,rp.stderr
            rows=Rows((dest/"report.html").read_text()).rows
            assert len(rows)==1
            no_formal(name+"-report",rows[0])
            copy_evidence(dest,name)
        else:
            # Failing closed before execution is allowed only with an
            # observable response. Physical compile/run is already proven.
            output=(p.stdout+p.stderr).decode(errors="replace").lower()
            assert p.returncode!=0 and any(s in output for s in
                ("qualif","authorit","unverified","formal","signoff","资格","签核","授权")),output
            OBSERVATIONS.append({"case":name,"status":"BLOCKED_BEFORE_RUN","returncode":p.returncode})
        return dest

    regress("regress-default",replay,{})
    regress("regress-explicit-full",replay,{"SVUT_QUALIFICATION":"FULL","SVUT_SMOKE":"0"})
    regress("regress-project-full",sample/"project/sim",{"SVUT_QUALIFICATION":"FULL","SVUT_SMOKE":"0"})

    # Even a coherent project-writable legacy judgment and summary cannot
    # authenticate an actual physical log or a site's approval. Construct the
    # historical sidecar from the real markerless execution (not fake PASS
    # log text); this forged authority claim must be rejected/downgraded.
    forged=root/"forged-historical";forged.mkdir()
    log=forged/"sim_tc_probe_00042.log"
    log.write_bytes(actual.stdout)
    digest=sha256(log.read_bytes()).hexdigest()
    payload={"schema":1,"testcase":"tc_probe","seed":"00042","execution":"SUCCESS",
        "qualification":"FULL","smoke":False,"custom_failure":False,"stale_reasons":[],
        "expected_event_run":"run-untrusted-historical","raw_sha256":digest,
        "original_result":{"execution":"SUCCESS","audit":"COMPLETE","qualification":"FULL",
            "reason":"declared field checks complete","failure_sources":[],"first_cause":None,
            "staleness":{"state":"CURRENT","reasons":[]},"formal_pass":True,"smoke_pass":False,"status":"PASS"}}
    (forged/"judgment_tc_probe_00042.json").write_text(json.dumps(payload)+"\n")
    (forged/"regress_summary.log").write_text("  DUT: blueprint_pipeline_alu | UVS 回归开始 (WAVE=0, COV=0, JOBS=1, TASKS=1)\n"
        "  tc_probe                 SEED=00042      : PASS\n  回归汇总: Total=1, PASS=1, FAIL=0\n")
    rp=run("forged-historical",[CLI,"uvs","report",forged],replay)
    if (forged/"report.html").is_file():
        rows=Rows((forged/"report.html").read_text()).rows
        assert len(rows)==1
        no_formal("forged-historical",rows[0])
    else:
        assert rp.returncode!=0
    assert sha256(log.read_bytes()).hexdigest()==digest
    copy_evidence(forged,"forged-historical")

(EVIDENCE/"observations.json").write_text(json.dumps(
    {"failures":FAILURES,"observations":OBSERVATIONS},ensure_ascii=False,indent=2)+"\n")
for item in OBSERVATIONS:
    print(json.dumps(item,ensure_ascii=False))
assert not FAILURES, FAILURES
print("Actual Icarus cannot self-authorize formal PASS across detached audit, live regression, or historical sidecar")
