"""ON03 F3: exercise actual CLI regression dispatch and report bucketing.

The complete candidate formal sample is the existing E01 controlled log.
Without a protected site grant even that complete raw evidence MUST remain
LIMITED/UNCHECKED. This test exercises the ordinary local, non-site path.
The authorized mixed PASS + SMOKE_PASS policy test is separate and must use
the real protected consumer inside private_authority_namespace.py. The smoke and fault logs are unmodified output from separate, actual
Icarus runs of generated projects with independent checking. A real Make
process transports the frozen F3 samples through the actual native regression
runner. No generated simulator or completed site qualification is fabricated.
"""
import argparse
from collections import Counter
import hashlib
import html.parser
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

p=argparse.ArgumentParser()
p.add_argument("cli",type=Path)
p.add_argument("iverilog",type=Path)
p.add_argument("vvp",type=Path)
p.add_argument("--evidence",type=Path)
args=p.parse_args()
cli=args.cli.resolve()
iverilog=args.iverilog.resolve()
vvp=args.vvp.resolve()
if os.name=="nt":
    print("POSIX Make transport fixture not applicable on Windows")
    sys.exit(77)
make=shutil.which("make")
assert make, "actual make required"
sample=Path(__file__).resolve().parents[2]/"examples/demo_alu.sv"

# Controlled E01 complete audit fixture, NOT a site-qualified PASS. Even
# with requested FULL, this unbound local fixture cannot authorize signoff.
FORMAL=(
    "[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0\n"
    "[SVUT_FIELDS_END_V1] COUNT=1\n"
    "[TB_TOP] SIMULATION PASS  |  DUT: demo_alu  |  TIME: 100\n"
)
UNCHECKED="[TB_TOP] SIMULATION PASS (BYPASS_SCB UNCHECKED)\n"
TIMEOUT="[TB_TOP][WATCHDOG] DRAIN TIMEOUT\n[TB_TOP] SIMULATION FAIL (WATCHDOG TIMEOUT)\n"
KEYS=("PASS","SMOKE_PASS","UNCHECKED","FAIL","ERROR","TIMEOUT")
CASE_STATUS={"tc_formal":"UNCHECKED","tc_smoke":"SMOKE_PASS","tc_unchecked":"UNCHECKED",
             "tc_fault":"FAIL","tc_error":"ERROR","tc_timeout":"TIMEOUT"}

class HtmlJudgments(html.parser.HTMLParser):
    def __init__(self,text):
        super().__init__()
        self.rows=[]
        self.feed(text)
    def handle_starttag(self,tag,attrs):
        d=dict(attrs)
        if tag=="tr" and "data-judgment" in d:
            self.rows.append(json.loads(d["data-judgment"]))

def sha(data):
    return hashlib.sha256(data).hexdigest()

def counter(cases):
    expected=Counter(CASE_STATUS[c] for c in cases)
    return {k:expected[k] for k in KEYS}

with tempfile.TemporaryDirectory(prefix="on03-f3-policy-") as temporary:
    root=Path(temporary).resolve()
    evidence=root/"evidence"
    evidence.mkdir()
    # Isolated local fixture. Preserve actual executable/path settings but
    # remove unrelated ambient run/provenance/qualification declarations.
    base={k:v for k,v in os.environ.items() if not k.startswith("SVUT_")}
    base["SVUT_QUALIFICATION"]="FULL"
    def run(name,argv,env=base,rc=None,cwd=root):
        proc=subprocess.run([str(x) for x in argv],cwd=cwd,env=env,
                            encoding="utf8",capture_output=True,timeout=45)
        (evidence/(name+".stdout")).write_text(proc.stdout,encoding="utf8")
        (evidence/(name+".stderr")).write_text(proc.stderr,encoding="utf8")
        (evidence/(name+".argv.json")).write_text(json.dumps([str(x) for x in argv],indent=2))
        print(name,"rc",proc.returncode,flush=True)
        if rc is not None:
            assert proc.returncode==rc,(name,proc.returncode,proc.stdout,proc.stderr)
        return proc

    logs=root/"inputs"
    logs.mkdir()
    (logs/"tc_formal.log").write_text(FORMAL)
    (logs/"tc_unchecked.log").write_text(UNCHECKED)
    (logs/"tc_timeout.log").write_text(TIMEOUT)
    for variant in ("smoke","fault"):
        src=root/(variant+".sv")
        rtl=sample.read_text()
        if variant=="fault":
            changed=rtl.replace("result_o} <= value_q;","result_o} <= value_q ^ 1;")
            assert changed!=rtl
            rtl=changed
        src.write_text(rtl)
        project=root/(variant+"-project")
        run(variant+"-create",[cli,"project-ir","create",src,project,"-m","demo_alu","-P","W=13"],rc=0)
        result=json.loads(run(variant+"-actual",[cli,"backend","quick",project,
            "--profile","alu","--iverilog",iverilog,"--vvp",vvp],
            rc=0 if variant=="smoke" else 1).stdout)
        assert result["judgment"]["qualification"]=="LIMITED",result
        assert result["judgment"]["formal_pass"] is False,result
        assert result["backend"]["verified_executable"] and result["actual_level"]=="L1",result
        assert result["judgment"]["status"]==CASE_STATUS["tc_"+variant],result
        assert result["log_sha256"]==sha(result["log"].encode()),result
        (logs/("tc_"+variant+".log")).write_bytes(result["log"].encode())
        (evidence/(variant+"-rtl.sha256")).write_text(sha(src.read_bytes())+"\n")
    # Real smoke log with first marker stripped: must be an ERROR, not formal.
    truncated=(logs/"tc_smoke.log").read_bytes().split(b"\n",1)[1]
    (logs/"tc_error.log").write_bytes(truncated)
    (evidence/"input-sha256.json").write_text(json.dumps({
        f.name:sha(f.read_bytes()) for f in logs.iterdir()},indent=2))
    # Copy controlled F3 input logs without alteration via real Make child.
    # The actual regression code captures real process dispositions, original
    # logs/digests, audit outcomes, ordered summary and HTML report.
    adapter=root/"transport.py"
    adapter.write_text("""import json, os, pathlib, sys
tc,seed,folder=sys.argv[1:4]
base=pathlib.Path(os.environ["F3_ROOT"])
raw=(base/"inputs"/(tc+".log")).read_bytes()
p=pathlib.Path(folder)
with (p/"actual-launches.jsonl").open("a") as stream:
    stream.write(json.dumps({"case":tc,"seed":seed,"pid":os.getpid(),
        "policy_env":os.environ.get("SVUT_REGRESS_POLICY"),
        "smoke_env":os.environ.get("SVUT_SMOKE")})+"\\n")
(p/("sim_"+tc+"_"+seed+".log")).write_bytes(raw)
sys.exit(1 if tc=="tc_fault" else 0)
""")
    (root/"Makefile").write_text(
        'sim:\n\t@"$(F3_PYTHON)" "$(F3_ROOT)/transport.py" "$(TC)" "$(SEED)" "$(LOG_DIR)"\n')
    base.update(F3_ROOT=str(root),F3_PYTHON=sys.executable)

    def actual(name,cases,policy,extra=None,use_env=False,bare=False,rc=0):
        output=evidence/name
        env={**base,**(extra or {})}
        cmd=[cli,"uvs","regress",make,output,"demo_alu","2"," ".join(cases),
             "0009","0","0","100","TEST_FAIL"]
        if use_env:
            env["SVUT_REGRESS_POLICY"]=policy
        elif not bare:
            cmd.extend(["--policy",policy])
        proc=run(name+"-regress",cmd,env,rc)
        # Explicit v3 policy reports all six buckets on every run. Do not
        # silently fold ERROR/TIMEOUT into FAIL or SMOKE_PASS into UNCHECKED.
        assert (output/"regress_summary.log").is_file(),(proc.stdout,proc.stderr)
        summary=(output/"regress_summary.log").read_text()
        footer=re.search(r"Total=(\d+), PASS=(\d+), SMOKE_PASS=(\d+), UNCHECKED=(\d+), FAIL=(\d+), ERROR=(\d+), TIMEOUT=(\d+)",summary)
        assert footer,summary
        count_total,*bins=map(int,footer.groups())
        assert count_total==len(cases) and dict(zip(KEYS,bins))==counter(cases),summary
        receipt=json.loads((output/"regress_policy.json").read_text())
        assert receipt["schema"]=="svut.regression.policy.v1" and receipt["policy"]==policy
        assert receipt["accepted"] is (rc==0)
        assert receipt["counts"]=={"TOTAL":len(cases),**counter(cases)},receipt
        launches=[json.loads(line) for line in (output/"actual-launches.jsonl").read_text().splitlines()]
        assert len(launches)==len(cases) and {x["case"] for x in launches}==set(cases),launches
        assert {x["seed"] for x in launches}=={"0009"},launches
        # The effective strict/default or one-run allowed policy is frozen
        # before launch. Inherited SMOKE must never leak into a child.
        assert {x["smoke_env"] for x in launches}=={"0"},launches
        assert {x["policy_env"] for x in launches}=={policy},launches
        judgments={}
        for c in cases:
            sidecar=json.loads((output/("judgment_"+c+"_0009.json")).read_text())
            raw=(output/("sim_"+c+"_0009.log")).read_bytes()
            original=sidecar["original_result"]
            assert sidecar["testcase"]==c and sidecar["seed"]=="0009",sidecar
            assert sidecar["raw_sha256"]==sha(raw)==sha((logs/(c+".log")).read_bytes()),sidecar
            assert original["status"]==CASE_STATUS[c],original
            assert original["formal_pass"] is False,original
            assert original["smoke_pass"] is (c=="tc_smoke"),original
            if c in ("tc_formal","tc_smoke","tc_fault"):
                assert original["qualification"]=="LIMITED",original
            judgments[c]=original
        run(name+"-report",[cli,"uvs","report",output],env,0)
        html_rows=HtmlJudgments((output/"report.html").read_text()).rows
        assert sorted(json.dumps(j,sort_keys=True) for j in html_rows)==sorted(
            json.dumps(j,sort_keys=True) for j in judgments.values()),(html_rows,judgments)
        return judgments

    smoke=["tc_smoke"]
    strict=actual("strict",smoke,"strict",rc=1)
    allowed=actual("single-allow",smoke,"allow-smoke")
    assert strict==allowed,"aggregate policy modified per-task qualification or buckets"
    assert actual("strict-next",smoke,"strict",rc=1)==strict
    assert actual("strict-inherited-smoke",smoke,"strict",
        extra={"SVUT_SMOKE":"1","SVUT_REGRESS_POLICY":"allow-smoke"},rc=1)==strict
    assert actual("gui-explicit-strict-env",smoke,"strict",extra={"SVUT_SMOKE":"1"},
                  use_env=True,rc=1)==strict
    assert actual("gui-explicit-allow-env",smoke,"allow-smoke",use_env=True)==strict
    assert actual("allow-overrides-inherited-strict",smoke,"allow-smoke",
        extra={"SVUT_REGRESS_POLICY":"strict","SVUT_SMOKE":"1"})==strict
    # A complete unmarked, unqualified raw log is not implicitly a smoke run.
    # It blocks even an explicit allow-smoke policy; site receipt is separate.
    mixed=["tc_formal","tc_smoke"]
    candidate=actual("untrusted-mixed-strict",mixed,"strict",rc=1)
    assert actual("untrusted-mixed-allow",mixed,"allow-smoke",rc=1)==candidate
    assert actual("untrusted-mixed-inherited",mixed,"strict",
        extra={"SVUT_SMOKE":"1","SVUT_REGRESS_POLICY":"allow-smoke"},rc=1)==candidate
    every=mixed+["tc_unchecked","tc_fault","tc_error","tc_timeout"]
    neg=actual("strict-faults",every,"strict",rc=1)
    assert actual("allow-faults",every,"allow-smoke",rc=1)==neg
    # Invalid policy must be rejected before any log files or Make child.
    bad=evidence/"invalid-policy"
    bad_args=[cli,"uvs","regress",make,bad,"demo_alu","1","tc_formal",
              "0009","0","0","100","TEST_FAIL","--policy","auto-promote"]
    assert run("invalid-policy",bad_args).returncode!=0 and not bad.exists()
    bad_env=evidence/"invalid-policy-env"
    bad_env_args=[cli,"uvs","regress",make,bad_env,"demo_alu","1","tc_formal",
                  "0009","0","0","100","TEST_FAIL"]
    assert run("invalid-inherited-policy",bad_env_args,{**base,"SVUT_REGRESS_POLICY":"auto-promote"}).returncode!=0 and not bad_env.exists()
    # Bare CLI and the generated stock Makefile are ordinary strict
    # regressions even when a parent shell inherited SVUT_SMOKE=1.
    assert actual("bare-inherited-smoke",smoke,"strict",extra={"SVUT_SMOKE":"1"},bare=True,rc=1)==strict
    assert actual("bare-clean-default",smoke,"strict",bare=True,rc=1)==strict
    stock=root/"smoke-project"/"sim"
    assert (stock/"Makefile").is_file() and "uvs regress" in (stock/"Makefile").read_text()
    bindir=root/"stock-bin"; bindir.mkdir()
    uvs=bindir/"uvs"
    uvs.write_text('''#!/bin/sh
set -eu
cp "$F3_ROOT/stock_uvsim" uvsim
chmod +x uvsim
'''); uvs.chmod(0o755)
    stock_uvsim=root/"stock_uvsim"
    stock_uvsim.write_text("#!"+sys.executable+"\n"+'''import os,sys,subprocess
from pathlib import Path
args=sys.argv[1:]
log=Path(args[args.index("-logfile")+1]);seed=args[args.index("-fixed_seed")+1]
tc=next(x[4:] for x in args if x.startswith("+TC="))
subprocess.run([sys.executable,str(Path(os.environ["F3_ROOT"])/"transport.py"),tc,seed,str(log.parent)],check=True)
'''); stock_uvsim.chmod(0o755)
    stockout="log/strict-default"
    stockenv={**base,"SVUT_SMOKE":"1","SVUT":str(cli),"PATH":str(bindir)+os.pathsep+base["PATH"]}
    stockrun=run("stock-make-ambient-smoke",[make,"--no-print-directory","regress","MODE=normal","TXN_NUM=100",
        "REGRESS_TCS=tc_smoke","REGRESS_SEEDS=0009","REGRESS_WAVE=0","REGRESS_COV=0","REGRESS_JOBS=1",
        "LOG_DIR="+stockout],stockenv,cwd=stock)
    assert stockrun.returncode!=0,(stockrun.stdout,stockrun.stderr)
    out=stock/stockout
    receipt=json.loads((out/"regress_policy.json").read_text())
    assert receipt["policy"]=="strict" and not receipt["accepted"] and receipt["counts"]=={"TOTAL":1,**counter(smoke)},receipt
    child=[json.loads(x) for x in (out/"actual-launches.jsonl").read_text().splitlines()]
    assert len(child)==1 and child[0]["seed"]=="0009" and child[0]["smoke_env"]=="0" and child[0]["policy_env"]=="strict",child
    assert (out/"sim_tc_smoke_0009.log").read_bytes()==(logs/"tc_smoke.log").read_bytes()
    assert json.loads((out/"judgment_tc_smoke_0009.json").read_text())["original_result"]==strict["tc_smoke"]
    shutil.copytree(out,evidence/"stock-make-output")
    (evidence/"README.txt").write_text(
        "F3: controlled unqualified complete/unchecked/timeout fixture only; actual Icarus smoke/fault captured. "
        "Actual Make transports sample logs through CLI. Not native commercial signoff or VA02.\n")
    if args.evidence:
        destination=args.evidence.resolve()
        assert not destination.exists(), "evidence directory must be new"
        shutil.copytree(evidence,destination)
        shutil.copytree(logs,destination/"raw-inputs")
print("ON03 F3 policy parity: strict and explicit one-run allow; all six bucket counters, raw/HTML, exact seed, no implicit promotion; authorized FULL fixture separate")
