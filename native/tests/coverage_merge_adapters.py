"""C04 real D07 production archives and physical E07 parameter matrix.

D07 uses the existing actual Verilator C02 component via a controlled make
launcher to exercise the original native regression bookkeeping. It is not
a licensed UVS run and is explicitly LIMITED; never a source of fabricated
C02 verified coverage. E07 uses native Icarus compiler/runtime with actual
DUT outputs and independent exact golden recipes.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def digest(b):return hashlib.sha256(b).hexdigest()
def put(path,j):path.write_text(json.dumps(j,indent=2)+"\n",encoding="utf-8")

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for k in ("cli","fixture","iverilog","vvp","ivl"):p.add_argument(k,type=Path)
    p.add_argument("--evidence",type=Path,required=True)
    p.add_argument("--legacy-matrix",type=Path)
    p.add_argument("--fixed-receipt",type=Path)
    p.add_argument("--fixed-evidence-root",type=Path)
    a=p.parse_args()
    cli,iv,vvp,ivl=(x.resolve()for x in (a.cli,a.iverilog,a.vvp,a.ivl))
    f=json.loads(a.fixture.read_text())
    original=Path(f["project"]);binary=Path(f["simulator"])
    a.evidence.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="c04-adapters-",dir=a.evidence.resolve()))
    print("C04 adapters evidence",work,flush=True)
    def call(args,label,ok=True,cwd=work,env=None,timeout=180):
        command=list(map(str,args));r=subprocess.run(command,cwd=cwd,env=env,text=True,capture_output=True,timeout=timeout)
        (work/(label+".command.log")).write_text("COMMAND: "+repr(command)+"\nRC:"+str(r.returncode)+"\n"+r.stdout+"\n"+r.stderr,encoding="utf-8")
        print(label,"rc",r.returncode,flush=True)
        assert r.returncode>=0 and (r.returncode==0)==ok,(label,r.returncode,r.stdout[-4000:],r.stderr[-8000:])
        return json.loads(r.stdout) if r.stdout.startswith("{")else r
    def summary(name,*capsules,ok=True):
        return call([cli,"coverage-merge","summarize",*capsules],name,ok=ok)
    def unavailable(group):
        assert group["complete"] is False and group["formal_signoff"] is False
        assert group["point_coverage"]["verified"]["value"] is None
        assert group["point_coverage"]["stimulated"]["value"] is None
        assert group["funnel"]["counts"]["accepted"]["count"] is None and group["points"]==[]
    # D07 exact native launch and expected multi-task/seed manifest. The
    # regression worker genuinely executes the accepted physical Verilator
    # binary. The selected controlled launcher is not production UVS.
    project=work/"history-project"
    shutil.copytree(original,project,ignore=shutil.ignore_patterns("log","wave","cov",".git",".ut-backup","uvsim","uvsim.exe"))
    sim=project/"sim"
    resolver=sim/"uvs"
    resolver.write_text("#!/bin/sh\nexit 19\n",encoding="utf-8");resolver.chmod(0o755)
    make=sim/"physical-make"
    make.write_text("#!"+sys.executable+"\n"+'''import os,sys,subprocess
from pathlib import Path
v=dict(x.split("=",1) for x in sys.argv[1:] if "=" in x)
tc,seed=v["TC"],v["SEED"];tag=tc+"_"+seed
case="funnel" if tc=="tc_a" else "empty"
p=subprocess.run([os.environ["C04_ACTUAL_BIN"],"+CASE="+case,"+MAX_ERR=1000",
                  "+SVUT_EVENT_RUN="+v["E03_RUN_ID"],"+SVUT_EVENT_TASK="+tag],capture_output=True)
Path(v["LOG_DIR"],"sim_"+tag+".log").write_bytes(p.stdout+p.stderr)
sys.exit(p.returncode)
''',encoding="utf-8");make.chmod(0o755)
    run="c0400001-0000-4000-8000-000000000001"
    parent="c0400000-0000-4000-8000-000000000001"
    cases=["tc_a","tc_b"];seeds=["00042","42"]
    location="log/run-"+run
    env={**os.environ,"PATH":str(sim)+os.pathsep+os.environ.get("PATH",""),
         "SVUT_EVENT_RUN":run,"SVUT_RUN_EVENTS":run,"SVUT_QUALIFICATION":"LIMITED",
         "SVUT_SMOKE":"0","SVUT_STALE_REASON":"","MODE":"normal","C04_ACTUAL_BIN":str(binary)}
    for k in ("MAKEFLAGS","MFLAGS","GNUMAKEFLAGS","MAKEOVERRIDES","MAKEFILES","SKIP_COMP","SVUT_TRIAGE_CONTEXT"):
        env.pop(k,None)
    call([cli,"uvs","regress",make,location,"elastic_pipe","4"," ".join(cases)," ".join(seeds),"0","0","17","NEVER"],
         "D07_actual_regress",ok=False,cwd=sim,env=env)
    logdir=sim/location
    manifest=logdir/"triage_run.json";native=json.loads(manifest.read_text())
    context=native["context"]
    assert native["run_id"]==run and context["project"]==digest(project.resolve().as_posix().encode())
    history=dict(version=2,kind="regression",target="regress",runId=run,parentRun=parent,
        projectKey=context["project"],logSubdirectory=logdir.name,
        transactions=context["transactions"],sourceRevision=context["revision"],sourceFingerprint=context["build_inputs"],
        sourceMake=context["rules_and_make"],sourceOptions=context["model_and_options"],sourceProfile=context["profile"],
        sourceProblem="",collected=True,total=4,pairs=[],logFingerprints={})
    for tc in cases:
        for seed in seeds:
            tag=tc+"_"+seed;log=logdir/f"sim_{tag}.log";side=json.loads((logdir/f"judgment_{tag}.json").read_text())
            assert side["run_manifest_sha256"]==sha(manifest) and side["raw_sha256"]==sha(log)
            raw=log.read_text()
            assert "[C01_PHYSICAL]"in raw, "controlled runner did not execute real physical fixture"
            assert "OFFER=100 ACCEPT=70 COMPLETE=70 ABORT=30"in raw if tc=="tc_a" else "OFFER=0 ACCEPT=0 COMPLETE=0 ABORT=0"in raw
            outcome=side["original_result"]
            history["pairs"].append(dict(testcase=tc,seed=seed,status=outcome["status"],judgment=outcome))
            history["logFingerprints"][logdir.name+"/"+log.name]=sha(log)
    historyfile=work/"history.json";put(historyfile,history)
    hc=work/"history-capsule"
    h=call([cli,"coverage-merge","capture",project,"--history",historyfile,"--out",hc],"D07_capture")
    assert h["kind"]=="history" and h["formal_signoff"] is False
    hs=summary("D07_summary",hc)
    assert hs["unique_runs"]==1 and len(hs["groups"])==1
    hg=hs["groups"][0];unavailable(hg)
    tasks=hg["runs"][0]["tasks"]
    assert len(tasks)==4 and {t["seed"]["raw"]for t in tasks}=={"00042","42"}
    assert {t["seed"]["domain"]for t in tasks}=={"manifest_u32"}
    assert all(t["identity"]["parent_run"]==parent for t in tasks)
    assert all(t["original_status"]==next(p["status"]for p in history["pairs"]if p["testcase"]==t["case"]and p["seed"]==t["seed"]["raw"])for t in tasks)
    assert summary("D07_duplicate",hc,hc)["groups"]==hs["groups"]
    # A missing expected task remains in the run inventory, even though
    # its original physical capture is no longer available.
    missing=logdir/"sim_tc_b_42.log";old=missing.read_bytes();missing.unlink()
    mc=work/"history-missing-capsule"
    call([cli,"coverage-merge","capture",project,"--history",historyfile,"--out",mc],"D07_missing_capture")
    ms=summary("D07_missing_task",mc);unavailable(ms["groups"][0])
    assert len(ms["groups"][0]["runs"][0]["tasks"])==4
    assert any(t["raw_sha256"]is None for t in ms["groups"][0]["runs"][0]["tasks"])
    cs=summary("D07_conflicting_run",hc,mc,ok=False)
    assert cs["conflicts"] and cs["unique_runs"]==0 and cs["complete"] is False
    missing.write_bytes(old)

    # Real E07 native Icarus parameter groups (two widths and a true
    # compile failure). Independent expected output is the input pin value.
    src=work/"matrix.sv";src.write_text("""module c04_matrix #(parameter W=8)(input logic clk,rst_n,input logic [W-1:0] a,output logic [W-1:0] y);
assign y=a;
if(W==13) begin: bad_width
  c04_missing_module not_a_cell();
end
endmodule
""",encoding="utf-8")
    base=work/"matrix-project"
    call([cli,"project-ir","create",src,base,"--clk","clk","--rst","rst_n","--rst_pol","low"],"E07_project")
    groups=[{"name":"byte","values":{"W":"8"}},{"name":"wide","values":{"W":"33"}},{"name":"broken","values":{"W":"13"}}]
    recipe=[{"reset":True,"drive":{"a":"zero"},"expect":{"y":{"value":"zero","mask":"ones"}}},
            {"reset":False,"drive":{"a":"seed_low"},"expect":{"y":{"value":"seed_low","mask":"ones"}}}]
    spec={"schema":"svut.parameter-sweep.v1","groups":groups,
          "cases":[{"name":"echo","variants":{"default":recipe}}],
          "seeds":["0001","18446744073709551615"],
          "backend":{"kind":"icarus","compiler":str(iv),"runtime":str(vvp),"iverilog_base":str(ivl)},
          "budget":{"jobs":2,"license_slots":1,"memory_mib":512,"memory_per_job_mib":256,
                    "disk_mib":32,"disk_per_task_mib":1,"timeout_seconds":60}}
    cfg=work/"matrix-spec.json";put(cfg,spec);session=work/"matrix"
    plan=call([cli,"parameter-sweep","plan",base,cfg,"--session",session],"E07_plan")
    assert plan["spec"]["seeds"]==["1","18446744073709551615"]
    assert plan["seed_spellings"]=={"1":"0001","18446744073709551615":"18446744073709551615"}
    assert {t["seed_raw"]for t in plan["tasks"]}=={"0001","18446744073709551615"}
    for t in plan["tasks"]:
        # Old normalized logical identity remains byte-for-byte canonical:
        # added raw metadata never changes effective runtime/cache key.
        assert t["task_id"]==digest(json.dumps([plan["nonce"],t["group_id"],t["case"],t["seed"]],separators=(",",":")).encode())
    call([cli,"parameter-sweep","run",session,"--approve",plan["plan_sha256"]],"E07_actual",ok=False)
    status=call([cli,"parameter-sweep","status",session],"E07_actual_status")
    assert status["summary"]["smoke_pass"]==4 and status["summary"]["compile_error"]==2,status
    assert status["summary"]["formal_pass"]==0
    good=[g for g in status["groups"]if g["name"]in("byte","wide")]
    assert len({g["native_cache_key"]for g in good})==2 and all(g["cold_builds"]==1 and g["cache_hits"]==1 for g in good)
    cap=work/"matrix-capsule"
    c=call([cli,"coverage-merge","capture-matrix",session,"--out",cap],"E07_capture")
    assert c["kind"]=="matrix" and c["session_id"]==plan["plan_sha256"]
    e=summary("E07_summary",cap)
    assert e["unique_runs"]==1 and len(e["groups"])==3 and len(e["matrix_sessions"])==1,e
    assert e["matrix_sessions"][0]["summary"]==status["summary"]
    assert {g["identity"]["parameter_set"]["values"]["W"]for g in e["groups"]}=={"8","33","13"}
    for g in e["groups"]:
        unavailable(g)
        assert len(g["expected_tasks"])==2
        assert {t["seed"]["raw"]for t in g["expected_tasks"]}=={"0001","18446744073709551615"}
        assert {t["seed"]["decimal"]for t in g["expected_tasks"]}=={"1","18446744073709551615"}
        for t in g["expected_tasks"]:
            assert t["seed"]["domain"]=="matrix_u64"
    copied=work/"matrix-copy";shutil.copytree(cap,copied)
    dup=summary("E07_duplicate",copied,cap)
    assert dup["unique_runs"]==1 and dup["duplicate_runs"]==1 and dup["groups"]==e["groups"]
    # Archive has exact original runtime bytes, not an editable status-only
    # JSON. Removing a physical attempt must fail the capsule recheck.
    raw=next(copied.rglob("runtime.log"));raw.unlink()
    invalid=summary("E07_missing_attempt",copied,ok=False)
    assert invalid["diagnostics"] and invalid["complete"] is False and invalid["unique_runs"]==0
    both=summary("D07_and_E07_separate",hc,cap)
    assert both["unique_runs"]==2 and len(both["groups"])==4 and not both["complete"]
    if a.legacy_matrix:
        old=work/"legacy-matrix-capsule"
        call([cli,"coverage-merge","capture-matrix",a.legacy_matrix.resolve(),"--out",old],"E07_legacy_actual_capture")
        legacy=summary("E07_legacy_actual_summary",old)
        assert all(t["seed"]["raw"]is None and t["seed"]["reason"]for g in legacy["groups"]for t in g["expected_tasks"])
        old_plan=json.loads((a.legacy_matrix/"plan.json").read_text())
        if "project_id"not in old_plan:
            assert legacy["matrix_sessions"][0]["project_id"]is None
            assert all(g["identity"]["project"]is None and g["identity"]["unverified_scope"]==old_plan["plan_sha256"]for g in legacy["groups"])
        joined=summary("E07_legacy_separate",cap,old)
        assert len(joined["groups"])==len(e["groups"])+len(legacy["groups"])
        assert not joined["complete"]
    fixed=a.fixed_receipt
    if fixed is None and a.fixed_evidence_root:
        candidates=sorted(a.fixed_evidence_root.glob("c01-fixed-*/actual.json"),key=lambda x:x.stat().st_mtime)
        assert candidates,"actual W42 fixed receipt required";fixed=candidates[-1]
    if fixed:
        actual=json.loads(fixed.read_text());fixed_project=fixed.parent/"project"
        assert actual["coverage_capture_scope_verified"] and actual["raw_log_verified"]
        fc=work/"fixed-capsule"
        call([cli,"coverage-merge","capture",fixed_project,"--receipt",fixed,"--out",fc],"actual_fixed_capture")
        fs=summary("actual_fixed_summary",fc);fg=fs["groups"][0]
        assert fs["unique_runs"]==1 and fs["complete"] is False and fg["complete"] is False
        assert fg["functional_complete"] is True and fg["funnel_complete"] is False
        assert {"generated","driven"}<=set(fg["unavailable_metrics"])
        assert fg["funnel"]["counts"]["generated"]["count"] is None and fg["funnel"]["counts"]["driven"]["count"] is None
        assert fg["funnel"]["counts"]["accepted"]["count"]==4 and fg["funnel"]["counts"]["completed_outputs"]["count"]==8
        assert fg["funnel"]["rates"]["accepted_per_driven"]["value"] is None
        assert fg["point_coverage"]["verified"]["numerator"]==fg["point_coverage"]["verified"]["denominator"]==3
        assert fg["point_coverage"]["verified"]["value"]==1.0 # only genuine C02 bins, not global closure
    print("C04 actual D07 physical controlled run/task evidence and E07 real Icarus matrix, no fabricated coverage, exact seed and unavailable/failed/missing gates PASS",flush=True)

if __name__=="__main__":main()
