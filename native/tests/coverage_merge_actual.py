"""C04 independent real producer / merge test, written before product code.

Reuse W4.2's actual compiled C02/P08 fixture only to avoid recompiling a
known environment. Every run below is a new scenario execution with original
E03 capture, F06 audit and S05 receipt; no hand-authored positive coverage.
Optional --full adds actual recompilation for changed definition/source.
"""
from pathlib import Path
import argparse
import hashlib
import json
import shutil
import subprocess
import sys
import tempfile

from coverage_funnel_actual import make_harness, replace, declaration

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def write(path, text):
    path.write_text(text, encoding="utf-8")

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("fixture", type=Path)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--verilator", type=Path)
    parser.add_argument("--full", action="store_true")
    parser.add_argument("--ui-fixture", type=Path)
    a=parser.parse_args()
    cli=a.cli.resolve()
    f=json.loads(a.fixture.read_text())
    a.evidence.mkdir(parents=True, exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="c04-merge-",dir=a.evidence.resolve()))
    print("C04 actual evidence",work,flush=True)
    original=Path(f["project"])
    binary=Path(f["simulator"])
    rtl=Path(f["dut"])
    original_receipt=Path(f["scenario"]["proof_args"][1])
    original_raw=Path(f["scenario"]["log"])
    protected=[original/"svut.project.json",original/".ut-state.json",rtl,binary,original_raw,original_receipt]
    frozen={str(p):sha(p)for p in protected}
    assert sha(original_raw)==f["scenario"]["log_sha256"]
    def call(args,label,ok=True,timeout=180,cwd=work):
        command=list(map(str,args))
        q=subprocess.run(command,cwd=cwd,text=True,capture_output=True,timeout=timeout)
        write(work/(label+".command.log"),"COMMAND: "+repr(command)+"\nEXIT:"+str(q.returncode)+"\n"+q.stdout+"\n"+q.stderr)
        print(label,"rc",q.returncode,flush=True)
        assert q.returncode>=0 and (q.returncode==0)==ok,(label,q.returncode,q.stdout[-4000:],q.stderr[-8000:])
        return json.loads(q.stdout) if q.stdout.startswith("{") else q
    def capture(project,receipt,name,ok=True):
        capsule=work/name
        result=call([cli,"coverage-merge","capture",project,"--receipt",receipt,"--out",capsule],name,ok=ok)
        if ok:assert capsule.is_dir() and result["formal_signoff"] is False,result
        else:assert not capsule.exists(),"failed capture must not publish a trusted package"
        return capsule
    def summarize(name,*capsules,ok=True):
        j=call([cli,"coverage-merge","summarize",*capsules],name,ok=ok)
        if isinstance(j,dict):
            assert j["schema"]=="svut.coverage.merge.v1" and j["formal_signoff"] is False,j
        return j
    # Real baseline red: original mounted canonical receipt, raw and project
    # all exist and match W42's independently accepted physical fixture.
    # The old CLI rejects the new product route. No new heavy build needed.
    first=capture(original,original_receipt,"baseline-capture")
    # New actual executions use an isolated project clone; original fixture
    # (including the immutable original simulator) must never be modified.
    project=work/"project"
    shutil.copytree(original,project,ignore=shutil.ignore_patterns("log","wave","cov",".git",".ut-backup","uvsim","uvsim.exe"))
    assert sha(project/"svut.project.json")==frozen[str(original/"svut.project.json")]
    def physical(name,seed,values,ok=True,which_project=project,sim=binary):
        stim=work/(name+".stim");bundle=work/(name+"-bundle");receipt=work/(name+".json")
        lines=["events=1 budget=120","set pin.rsp_ready=1","set pin.unused=1"]
        for n,value in enumerate(values,1):
            lines.extend([f"send timeout=8 pin.req_data={value}",f"await complete={n} timeout=8"])
        lines.append("delay ticks=2")
        write(stim,"\n".join(lines)+"\n")
        call([cli,"scenario",stim,"--project",which_project,"--seed",seed,"-o",bundle],name+"_generate")
        call([cli,"scenario","run",which_project,bundle,"--sim",sim,"--case","tc_sanity","--audit",receipt],name+"_actual",ok=ok)
        proof=json.loads(receipt.read_text());raw=receipt.parent/proof["capture_file"]
        assert proof["scenario_seed"]==seed and proof["task_id"]=="tc_sanity_"+seed
        assert proof["raw_log_verified"] and proof["schedule"]["prefix_verified"] and sha(raw)==proof["capture_sha256"],proof
        assert proof["raw_audit"]["verdict"]==("COMPLETE"if ok else "FAIL"),proof
        report=call([cli,"coverage","analyze",which_project,raw,"--run",proof["run_id"],"--task",proof["task_id"],
            "--log-sha256",sha(raw),"--receipt",receipt],name+"_independent_C02")
        assert report["evidence"]["state"]=="complete" and report["evidence"]["qualification"]=="scenario_receipt_limited"
        assert report["funnel"]["counts"]["accepted"]["count"]==len(values)
        return proof,receipt,raw,report
    r1,p1,raw1,v1=physical("one","00042",[7,8])
    r2,p2,raw2,v2=physical("two","42",[7,9])
    assert r1["run_id"]!=r2["run_id"] and r1["task_id"]!=r2["task_id"]
    assert r1["simulator_sha256"]==r2["simulator_sha256"]==sha(binary)
    def point(report,id):return next(p for p in report["points"]if p["id"]==id)
    for v in (v1,v2):
        assert point(v,"target_min2")["verified"]["hits"]==1
        assert point(v,"target_min2")["verified"]["covered"] is False
    cap1=capture(project,p1,"one-capture");cap2=capture(project,p2,"two-capture")
    merged=summarize("merged",cap1,cap2)
    assert merged["unique_runs"]==2 and merged["duplicate_runs"]==0 and not merged["conflicts"],merged
    assert len(merged["groups"])==1,merged
    g=merged["groups"][0]
    assert g["complete"] is True and len(g["runs"])==2,g
    assert g["funnel"]["counts"]["accepted"]["count"]==4 and g["funnel"]["counts"]["required"]["count"]==4
    p=point(g,"target_min2")
    assert p["min_hits"]==2 and p["stimulated"]["hits"]==p["verified"]["hits"]==2
    assert p["stimulated"]["covered"] is True and p["verified"]["covered"] is True,p
    assert p["verified"]["first"]["run_id"] in {r1["run_id"],r2["run_id"]}
    assert p["verified"]["first"]["raw_sha256"] in {sha(raw1),sha(raw2)}
    # Run/task/parent identities and exact seed spellings remain separate from
    # the compatibility key; the two seeds are neither numbers nor duplicates.
    seeds={task["seed"]["raw"]for run in g["runs"]for task in run["tasks"]}
    assert seeds=={"00042","42"},g["runs"]
    assert all(task["seed"]["domain"]=="scenario_u64"for run in g["runs"]for task in run["tasks"])
    axes={"project","revision","build","run","task","parent_run","parameter_set","model","rule_set"}
    assert all(set(task["identity"])==axes for run in g["runs"]for task in run["tasks"])
    # Byte-identical replay of an exported capsule, at a different directory
    # path, remains exactly the same raw execution. Import order is irrelevant.
    copy=work/"one-copy";shutil.copytree(cap1,copy)
    dup=summarize("duplicate",cap2,cap1,copy,cap2)
    assert dup["unique_runs"]==2 and dup["duplicate_runs"]==2 and not dup["conflicts"],dup
    assert dup["groups"]==merged["groups"],dup
    # Original raw or receipt changed after run: no new capture may be minted.
    tamper=work/"tampered-original";tamper.mkdir()
    shutil.copyfile(p1,tamper/p1.name)
    write(tamper/raw1.name,raw1.read_text()+"\nchanged raw after actual run\n")
    capture(project,tamper/p1.name,"tampered-rejected",ok=False)
    shutil.copyfile(raw1,tamper/raw1.name)
    bad=json.loads(p1.read_text());bad["task_id"]=r2["task_id"]
    write(tamper/p1.name,json.dumps(bad))
    capture(project,tamper/p1.name,"task-conflict-rejected",ok=False)
    # A sparse oversized original must be rejected on physical byte size
    # before hashing or copying it. This is an actual file-bound failure
    # without allocating hundreds of MiB on disk.
    shutil.copyfile(p1,tamper/p1.name)
    with (tamper/raw1.name).open("wb")as sparse:sparse.truncate(512*1024*1024+1)
    capture(project,tamper/p1.name,"oversized-original-rejected",ok=False)
    assert "oversized" in (work/"oversized-original-rejected.command.log").read_text()
    (tamper/raw1.name).unlink()
    # A changed imported capsule cannot be considered a harmless duplicate.
    altered=work/"altered-copy";shutil.copytree(cap1,altered)
    raws=[p for p in altered.rglob("*")if p.is_file() and sha(p)==sha(raw1)]
    assert raws,"capsule must preserve original raw E03 bytes"
    for rp in raws:rp.unlink()
    bad_summary=summarize("missing-raw",cap1,cap2,altered,ok=False)
    if isinstance(bad_summary,dict):
        assert bad_summary["conflicts"] or bad_summary.get("diagnostics")
        assert not bad_summary.get("complete",False)
    # Actual missing F06 check at req_data70, not simulated by editing a
    # positive log. Exact maximum scenario seed must survive all boundaries.
    rf,pf,rawf,vf=physical("fault","18446744073709551615",[7,70],ok=False)
    assert point(vf,"target_min2")["stimulated"]["hits"]==1
    failed=capture(project,pf,"fault-capture")
    partial=summarize("failed-task",cap1,cap2,failed)
    assert partial["unique_runs"]==3 and len(partial["groups"])==1
    pg=partial["groups"][0]
    assert pg["complete"] is False
    assert pg["point_coverage"]["verified"]["value"] is None
    assert any(task["seed"]["raw"]=="18446744073709551615"
               for run in pg["runs"]for task in run["tasks"])
    # A failed task's actual stimulus evidence stays visible, but never
    # makes the successful verified aggregate look like a full pass.
    assert point(pg,"target_min2")["stimulated"]["known_hits"]==3
    assert point(pg,"target_min2")["verified"]["known_hits"]==2
    # C01's detached unknown diagnostic is not an original run receipt.
    unknown=Path(f["log"]).parent/"diagnostic_unknown.log"
    assert unknown.is_file()
    assert sha(unknown)!=sha(original_raw)
    shutil.copyfile(unknown,tamper/raw1.name)
    shutil.copyfile(p1,tamper/p1.name)
    capture(project,tamper/p1.name,"unknown-not-proof",ok=False)
    incompatible_capsules=[]
    if a.full:
        assert a.verilator and a.verilator.is_file(),"--full requires actual Verilator"
        def compile_actual(proj,source,name):
            env=proj/"tb/env";copy=work/(name+"-env");shutil.copytree(env,copy)
            replace(copy/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;",1)
            replace(copy/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
            replace(copy/"dut_rm.sv","const ref dut_txn win","input dut_txn win",1)
            replace(copy/"dut_driver.sv","            #0;","            #1ps;",1)
            harness=work/(name+"-bench.sv");write(harness,make_harness());obj=work/(name+"-obj")
            call([a.verilator.resolve(),"--binary","--timing","-Wno-fatal","--timescale","1ns/1ps","-CFLAGS","-std=c++20","-j","1",
                "--top-module","p08_dynamic","--Mdir",obj,"-I"+str(copy),source,harness],name+"_real_compile",timeout=420)
            return obj/"Vp08_dynamic"
        changed=declaration()
        next(p for p in changed["points"]if p["id"]=="target_min2")["min_hits"]=3
        newplan=work/"changed-definition.json";write(newplan,json.dumps(changed))
        review=call([cli,"project-ir","scenario-coverage",project,newplan],"changed_definition_preview")
        assert review["committed"] is False
        call([cli,"project-ir","scenario-coverage",project,newplan,"--accept",review["review_digest"]],"changed_definition_apply")
        newbin=compile_actual(project,rtl,"changed-definition")
        nr,np,_,nrep=physical("changed-definition-run","43",[7],which_project=project,sim=newbin)
        assert point(nrep,"target_min2")["min_hits"]==3
        assert nr["project_id"]==r1["project_id"]
        incompatible=capture(project,np,"changed-definition-capture");incompatible_capsules.append(incompatible)
        separate=summarize("different-definition",cap1,cap2,incompatible)
        assert len(separate["groups"])==2 and separate["unique_runs"]==3
        assert sorted(point(gg,"target_min2")["min_hits"]for gg in separate["groups"])==[2,3]
        # Actual different source (same module/interface/line count) from
        # a new independently regenerated canonical project; not a fake hash.
        src=work/"source-revision.sv"
        data=rtl.read_text();write(src,data.replace("rsp_data<=req_data;","rsp_data<=req_data ^ 8'h00;",1))
        assert sha(src)!=sha(rtl) and len(src.read_text().splitlines())==len(data.splitlines())
        other=work/"source-project"
        call([cli,"project-ir","create",src,other,"--clk","clk","--rst","rst_n","--elastic",f["elastic"],"--scenario-coverage",f["plan"]],"different_source_create")
        rm=other/"tb/env/dut_rm.sv"
        code=rm.read_text();start=code.index("// USER_CODE_BEGIN: rm0");end=code.index("// USER_CODE_END: rm0",start)
        write(rm,code[:start]+"""// USER_CODE_BEGIN: rm0
        exp_txn.rsp_data = in_txn.req_data;
        exp_txn.check_rsp_data = in_txn.req_data <= 8'd60;
        """+code[end:])
        call([cli,"sync",other,"--save","--accept-disk"],"different_source_reviewed_rm")
        otherbin=compile_actual(other,src,"different-source")
        sr,sp,_,_=physical("different-source-run","44",[7],which_project=other,sim=otherbin)
        assert sr["compile_identity"]!=r1["compile_identity"]
        sourcecap=capture(other,sp,"different-source-capture");incompatible_capsules.append(sourcecap)
        separate=summarize("different-source",cap1,cap2,sourcecap)
        assert len(separate["groups"])==2 and separate["unique_runs"]==3
    # First-hit route is an actual raw evidence locator, not a UI-only guess.
    locator=point(g,"target_min2")["verified"]["first"]
    original_capsule=next(c for c in (cap1,cap2)
        if json.loads((c/"manifest.json").read_text())["capsule_sha256"]==locator["capsule_sha256"])
    located=call([cli,"coverage-merge","locate",original_capsule,"--locator",json.dumps(locator)],"exact_first_hit")
    assert located["event_seq"]==locator["event_seq"] and sha(Path(located["raw_path"]))==locator["raw_sha256"]
    wrong=dict(locator,event_seq=locator["event_seq"]+1)
    call([cli,"coverage-merge","locate",original_capsule,"--locator",json.dumps(wrong)],"wrong_first_hit",ok=False)
    if a.ui_fixture:
        a.ui_fixture.parent.mkdir(parents=True,exist_ok=True)
        write(a.ui_fixture,json.dumps({"project":str(original),"original_receipt":str(original_receipt),
            "capsules":[str(cap1),str(cap2)],"failed":str(failed),"locator":locator,
            "incompatible":[str(c)for c in incompatible_capsules]},indent=2)+"\n")
    assert {str(p):sha(p)for p in protected}==frozen,"independent producer fixture changed"
    print("C04 actual independent runs, min-hit aggregation, exact seed, idempotence and incompatible/negative proof gates",flush=True)

if __name__=="__main__":main()
