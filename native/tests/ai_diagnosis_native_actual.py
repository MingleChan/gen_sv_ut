"""M02 native E01 task proof: real retained simulator event/sidecar only.

No simulation or manufactured matched event. Run on the actual D07/W51
producer capture. Mutation negatives use a disposable test-owned clone;
the genuine project, raw log, judgment and manifest remain byte/mtime exact.
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

TAG=b"[SVUT_EVENT_V2] "
IDENTITY=("run_id","task_id","domain","epoch","channel","input_seq","beat","field","event_seq")
DECIMAL={"epoch","input_seq","beat","event_seq","tick","sim_time_fs","width"}

def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def snapshot(p):
    return {str(f.relative_to(p)):(sha(f),f.stat().st_mtime_ns)
            for f in p.rglob("*") if f.is_file() and not f.is_symlink()}
def native_rows(path):
    rows={}
    with path.open("rb") as f:
        for n,line in enumerate(f,1):
            if not line.startswith(TAG):continue
            wire=line.rstrip(b"\r\n");event=json.loads(wire[len(TAG):])
            seq=str(event["event_seq"]);assert seq not in rows
            rows[seq]=(n,event,hashlib.sha256(wire).hexdigest())
    return rows
def norm(key,value):return str(value) if key in DECIMAL and value is not None else value

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("cli",type=Path);p.add_argument("project",type=Path);p.add_argument("proof_dir",type=Path)
    p.add_argument("case");p.add_argument("seed");p.add_argument("--evidence",type=Path,required=True)
    a=p.parse_args();cli=a.cli.resolve();project=a.project.resolve();proof=a.proof_dir.resolve();task=a.case+"_"+a.seed
    raw=proof/("sim_"+task+".log");judgment=proof/("judgment_"+task+".json");manifest=proof/"triage_run.json"
    assert raw.is_file() and judgment.is_file() and manifest.is_file()
    record=json.loads(judgment.read_text());run=record["expected_event_run"];digest=sha(raw)
    assert record["testcase"]==a.case and record["seed"]==a.seed and record["expected_event_task"]==task
    assert record["raw_sha256"]==digest and record["original_result"]["audit"]=="FAIL" and not record["original_result"]["formal_pass"],record
    assert record["run_manifest_sha256"]==sha(manifest)
    rows=native_rows(raw);assert rows and all(e["run_id"]==run and e["task_id"]==task for _,e,_ in rows.values())
    selected=next(seq for seq,(_,e,_) in rows.items() if e["event"]=="COMPARE" and e["result"]=="MATCH" and e["input_seq"] is not None)
    target=rows[selected][1]
    a.evidence.mkdir(parents=True,exist_ok=True);out=Path(tempfile.mkdtemp(prefix="m02-native-",dir=a.evidence.resolve()))
    frozen=snapshot(project)
    def unchanged():assert snapshot(project)==frozen,"original actual native task evidence changed"
    def call(name,proj=project,pf=proof,log=raw,original_run=run,case=a.case,seed=a.seed,
             task_id=task,raw_sha=digest,ok=True):
        cmd=[cli,"ai","diagnose",proj,"--log",log,"--run",original_run,"--task",task_id,
             "--log-sha256",raw_sha,"--proof-dir",pf,"--case",case,"--seed",seed,"--event-seq",selected]
        cmd=list(map(str,cmd));response=subprocess.run(cmd,cwd=out,text=True,capture_output=True,timeout=90)
        (out/(name+".command.log")).write_text("COMMAND "+repr(cmd)+"\nEXIT "+str(response.returncode)+"\n"+response.stdout+response.stderr)
        j=json.loads(response.stdout);(out/(name+".report.json")).write_text(json.dumps(j,indent=2)+"\n")
        assert j["schema"]=="svut.ai.diagnosis.v1" and j["read_only"] and j["formal_signoff"] is False
        if not ok:
            assert response.returncode in (1,2) and j["state"] in ("invalid","unavailable") and not j["facts"] and j["reason"],(name,j,response.stderr)
        else:
            assert response.returncode==0 and j["state"]=="verified",(name,j,response.stderr)
            scope=j["scope"]
            assert scope["run_id"]==run and scope["task_id"]==task and scope["seed_raw"]==a.seed
            assert scope["raw_sha256"]==digest and scope["proof_sha256"]==sha(judgment)
            assert scope["original_audit"]=="FAIL" and scope["original_result"]==record["original_result"]
            assert scope["qualification"]=="original_task_digest_verified" and scope["original_project_id"] is None
            assert "unavailable" in scope["source_applicability"] and scope["current_project_id"]==json.loads((project/"svut.project.json").read_text())["project_id"]
            assert 0<len(j["facts"])<=64
            seen=[]
            for fact in j["facts"]:
                assert fact["classification"]=="fact"
                cite=fact["citation"];seq=cite["event_seq"];line,event,line_sha=rows[seq];seen.append(seq)
                assert cite["raw_sha256"]==digest and cite["line"]==str(line) and cite["line_sha256"]==line_sha
                rel=Path(cite["relative_file"])
                assert not rel.is_absolute() and ".." not in rel.parts and rel==log.relative_to(proj)
                for k in IDENTITY:assert cite[k]==norm(k,event[k]),(k,cite,event)
                e=fact["event"]
                for k,raw_key in (("kind","event"),("result","result"),("tick","tick"),("sim_time_fs","sim_time_fs"),
                                  ("width","width"),("expected","expected"),("actual","actual"),("mask","compare_mask")):
                    assert e[k]==norm(raw_key,event[raw_key]),(k,e,event)
                if seq!=selected:
                    assert all(event[k]==target[k] for k in ("run_id","task_id","domain","epoch","channel","input_seq"))
                    assert event["beat"] in (target["beat"],None)
            assert selected in seen and len(seen)==len(set(seen))
            assert all(x["status"]=="unverified" for x in j["hypotheses"])
        unchanged();return j

    valid=call("actual_original_native_task")
    call("native_wrong_run",original_run=run+"-other",ok=False)
    call("native_wrong_seed_spelling",seed=str(int(a.seed)),ok=False)
    call("native_wrong_task",task_id=a.case+"_wrong",ok=False)
    # Disposable copy retains all actual project bytes/proof. An exact clone
    # retains historical evidence, never gains original project provenance.
    clone=out/"disposable-native-project";shutil.copytree(project,clone)
    copy_proof=clone/proof.relative_to(project);copy_raw=copy_proof/raw.name;copy_judgment=copy_proof/judgment.name
    again=call("exact_copy_historical_only",clone,copy_proof,copy_raw)
    assert [x["id"] for x in again["facts"]]==[x["id"] for x in valid["facts"]]
    original=copy_judgment.read_bytes();st=copy_judgment.stat()
    for name,key,changed in [
        ("native_modified_sidecar_run","expected_event_run",run+"-other"),
        ("native_modified_sidecar_seed","seed",str(int(a.seed))),
        ("native_modified_sidecar_raw_hash","raw_sha256","0"*64),
        ("native_modified_original_verdict","original_result",dict(record["original_result"],status="PASS"))]:
        j=copy.deepcopy(record);j[key]=changed;copy_judgment.write_text(json.dumps(j)+"\n")
        before=snapshot(clone);call(name,clone,copy_proof,copy_raw,ok=False);assert snapshot(clone)==before
    copy_judgment.write_bytes(original);os.utime(copy_judgment,ns=(st.st_atime_ns,st.st_mtime_ns))
    # Same raw bytes under another filename are not the captured task path.
    foreign=copy_proof/"alternate.log";shutil.copy2(copy_raw,foreign)
    call("native_same_raw_wrong_capture_path",clone,copy_proof,foreign,ok=False)
    call("native_foreign_proof_dir",clone,proof,copy_raw,ok=False)
    # Actual bytes are changed under same length/mtime. Caller supplies the
    # authentic captured digest; no facts may come from the changed file.
    buf=copy_raw.read_bytes();match=b'"result": "MATCH"' if b'"result": "MATCH"' in buf else b'"result":"MATCH"'
    assert match in buf
    mutated=buf.replace(match,match.replace(b"MATCH",b"DIFF "),1);assert len(mutated)==len(buf) and mutated!=buf
    time=copy_raw.stat();copy_raw.write_bytes(mutated);os.utime(copy_raw,ns=(time.st_atime_ns,time.st_mtime_ns))
    call("native_raw_same_size_mtime_tamper",clone,copy_proof,copy_raw,ok=False)
    unchanged();print("M02 native actual E01 task",task,"original",record["original_result"]["audit"],"events",len(rows),"facts",len(valid["facts"]),"negatives 10 PASS",out,flush=True)

if __name__=="__main__":main()
