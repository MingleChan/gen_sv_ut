"""Actual C01 parallel SEND accounting and structured weight source scope.

Reuse the already executed canonical Verilator component from the real
100/70/60 fixture. Do not touch original project, raw log or binary.
"""
import argparse
import hashlib
import json
import shutil
import subprocess
import tempfile
from pathlib import Path
from scenario_parallel_test import POSITIVE, DEADLOCK
from p08_class import rows

def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("cli",type=Path);p.add_argument("fixture",type=Path);p.add_argument("--evidence",type=Path,required=True)
    a=p.parse_args();cli=a.cli.resolve();f=json.loads(a.fixture.read_text())
    a.evidence.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="c01-extensions-",dir=a.evidence.resolve()))
    print("C01 extensions evidence",work,flush=True)
    project=Path(f["project"]);binary=Path(f["simulator"]);raw=Path(f["log"])
    protected=[project/"svut.project.json",project/".ut-state.json",project/"tb/env/dut_txn.sv",project/"tb/env/dut_scenario_events.svh",binary,raw]
    frozen={str(x):sha(x)for x in protected}
    assert frozen[str(raw)]==f["log_sha256"]
    def put(path,s):path.write_text(s,encoding="utf-8")
    def run(argv,label,ok=True,timeout=120):
        argv=list(map(str,argv))
        q=subprocess.run(argv,cwd=work,text=True,capture_output=True,timeout=timeout)
        put(work/(label+".log"),"COMMAND: "+repr(argv)+"\nRC: "+str(q.returncode)+"\n"+q.stdout+"\n"+q.stderr)
        assert (q.returncode==0)==ok,(label,q.returncode,q.stdout[-6000:],q.stderr[-10000:])
        return q
    def clone_project(path):
        shutil.copytree(project,path,ignore=shutil.ignore_patterns("log","wave","cov",".git",".ut-backup","uvsim","uvsim.exe"))
        assert sha(path/"svut.project.json")==frozen[str(project/"svut.project.json")]
        return path
    target=clone_project(work/"parallel-project")
    # Same real resource serialization and bounded nested loop as S07 gated
    # fixture, but known request values <=60 meet this actual RM's obligations.
    plan=POSITIVE.replace("pin.req_data=rand","pin.req_data=6").replace("0xa5","0x2a")
    def physical(name,source,ok,expected,planned):
        stim=work/(name+".stim");bundle=work/name;receipt=work/(name+".json");put(stim,source)
        layout=json.loads(run([cli,"scenario",stim,"--project",target,"--seed","00042","-o",bundle],name+"_generate").stdout)
        assert layout["program"]["parallel"] is True and layout["program"]["planned_sends"]==planned
        run([cli,"scenario","run",target,bundle,"--sim",binary,"--case","tc_sanity","--audit",receipt],name+"_actual",ok=ok)
        r=json.loads(receipt.read_text())
        assert r["scenario_seed"]=="00042" and r["schedule"]["prefix_verified"] and r["schedule"]["parallel"]["proof_verified"]
        path=receipt.parent/r["capture_file"];events=rows(path.read_text())
        assert sha(path)==r["capture_sha256"]
        assert [len([e for e in events if e["event"]==k])for k in ("OFFER","ACCEPT","COMPLETE")]==[expected]*3
        report=json.loads(run([cli,"coverage","analyze",target,path,"--run",r["run_id"],"--task",r["task_id"],
             "--log-sha256",sha(path),"--receipt",receipt],name+"_coverage").stdout)
        assert report["evidence"]["qualification"]=="scenario_receipt_limited" and not report["formal_signoff"],report
        c=report["funnel"]["counts"]
        assert [c[k]["count"]for k in ("generated","driven","accepted","completed_outputs","compared_transactions")]==[expected]*5,c
        # Physical generation prefix is actual materialized SENDs, not
        # planned repetitions or unreachable post-deadlock actions.
        generation=[json.loads(x.split(" ",1)[1])for x in path.read_text().splitlines()
                    if x.startswith("[SVUT_COVERAGE_ROW_V1] ") and '"kind":"GENERATED"' in x]
        assert len(generation)==expected
        return r,report
    good,report=physical("parallel",plan,True,6,6)
    assert good["schedule"]["status"]=="COMPLETE" and good["schedule"]["parallel"]["actual_resource_transitions"]==4
    dead,report_dead=physical("deadlock",DEADLOCK,False,1,2)
    assert dead["schedule"]["status"]=="FAIL" and "DEADLOCK" in dead["schedule"]["reason"],dead
    assert report_dead["evidence"]["original_audit"]=="FAIL",report_dead

    # Real named-user-region reviewed distribution in a separate project
    # copy. Since its raw source is the *original* independent diagnostic
    # run, these values must be displayed as current configuration only;
    # neither measured probability nor attributed to the stored run.
    current=clone_project(work/"weights-current-project")
    txn=current/"tb/env/dut_txn.sv";base=txn.read_text();anchor="constraint c_user_custom {"
    assert base.count(anchor)==1
    put(txn,base.replace(anchor,anchor+"\n        req_data dist { 7 := 80, 8 := 20 };",1))
    run([cli,"sync",current,"--save","--accept-disk"],"structured_weights_review")
    doc=json.loads((current/"svut.project.json").read_text())
    configured=doc["extensions"]["managed_stimulus"]
    assert any(x["sig"]=="req_data" and x["typ"]=="dist" and "80" in x["val"] and "20" in x["val"]for x in configured),configured
    weighted=json.loads(run([cli,"coverage","analyze",current,raw,"--run",f["run"],"--task",f["task"],
        "--log-sha256",f["log_sha256"]],"structured_weights_diagnostic").stdout)
    w=weighted["funnel"]["configured_weights"]
    assert weighted["evidence"]["qualification"]=="diagnostic_only" and not weighted["formal_signoff"]
    assert w["state"]=="configured" and w["scope"]=="current_project_declaration" and w["run_bound"] is False,w
    assert len(w["items"])==1 and w["items"][0]["unit"]=="configured_weight_expression",w
    assert w["items"][0]["signal"]=="req_data" and "80" in w["items"][0]["declared_distribution"] and "20" in w["items"][0]["declared_distribution"]
    assert "not attributed" in w["reason"] and "measured frequencies" in w["reason"]
    assert [weighted["funnel"]["counts"][k]["count"]for k in ("driven","accepted","compared_transactions")]==[100,70,60]
    crlf=work/"physical-crlf.log"
    crlf.write_bytes(raw.read_bytes().replace(b"\n",b"\r\n"))
    c=json.loads(run([cli,"coverage","analyze",current,crlf,"--run",f["run"],"--task",f["task"],
        "--log-sha256",sha(crlf)],"actual_crlf_analysis").stdout)
    assert c["evidence"]["raw_sha256"]==sha(crlf) and c["evidence"]["qualification"]=="diagnostic_only"
    assert [c["funnel"]["counts"][k]["count"]for k in ("driven","accepted","compared_transactions")]==[100,70,60]
    run([cli,"coverage","analyze",current,crlf,"--run",f["run"],"--task",f["task"],
        "--log-sha256",f["log_sha256"]],"old_sha_refuses_crlf",ok=False)
    assert {str(x):sha(x)for x in protected}==frozen
    print("C01 actual parallel six generation/physical/check, deadlock prefix one of two; reviewed 80:20 configuration explicitly not measured or attributed to original run",flush=True)

if __name__=="__main__":main()
