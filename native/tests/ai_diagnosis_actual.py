"""M02 test-first: actual retained E03 raw and actual scenario receipt.

Uses genuine W42CoverageActual/S05 DUT binary; no manufactured positive
events, no DUT source inference. Each preserving/modified receipt negative
is derived from a real produced log. This test never calls an AI service.
"""
import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

TAG = b"[SVUT_EVENT_V2] "
FAILURE={"DIFF","UNKNOWN","SKIP","MISSING","EXTRA","VALID_X","TIMEOUT","FAIL"}
KINDS={"COMPARE","OBSERVE","OFFER","ACCEPT","AVAILABLE","COMPLETE","CANCEL","TIMEOUT","DRAIN","EXPECT","ISSUE","SAMPLE"}
RESULTS={"MATCH","DIFF","UNKNOWN","SKIP","MISSING","EXTRA","VALID_X","TIMEOUT","FAIL","OK","NONE"}
KEYS=("run_id","task_id","domain","epoch","channel","input_seq","beat","field","event_seq")
DIGITS={"epoch","input_seq","beat","event_seq","tick","sim_time_fs","width"}

def sha(path):
    h=hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda:stream.read(65536),b""):h.update(chunk)
    return h.hexdigest()

def put(path,obj):
    path.write_text(json.dumps(obj,ensure_ascii=False,indent=2)+"\n",encoding="utf-8")

def raw_events(path):
    rows={}
    with path.open("rb") as stream:
        for line_no,line in enumerate(stream,1):
            if not line.startswith(TAG):continue
            j=json.loads(line[len(TAG):])
            seq=str(j["event_seq"])
            assert seq not in rows,(path,seq)
            rows[seq]=(line_no,j)
    assert rows,path
    return rows

def snapshot(root):
    return {str(p.relative_to(root)):(sha(p),p.stat().st_mtime_ns)
            for p in root.rglob("*") if p.is_file() and not p.is_symlink()}

def norm(value,key):
    return str(value) if key in DIGITS and value is not None else value

def citation_fields(event):
    return {k:norm(event[k],k) for k in KEYS}

def projection_gate(report,source):
    projection=report["model_projection"]
    assert projection["kind"]=="diagnostic" and len(projection["facts"])==len(report["facts"]),projection
    by_id={fact["id"]:fact for fact in report["facts"]}
    assert len(by_id)==len(report["facts"])
    for row in projection["facts"]:
        assert set(row)=={"citation_id","event","result","event_seq","epoch","tick","sim_time_fs","input_seq","beat","width",
                          "domain_alias","channel_alias","field_alias","expected","actual","mask"},row
        fact=by_id[row["citation_id"]];cite=fact["citation"];e=fact["event"]
        assert row["event"] in KINDS and row["result"] in RESULTS
        assert row["event"]==e["kind"] and row["result"]==e["result"]
        for key in ("tick","sim_time_fs","width","expected","actual","mask"):assert row[key]==e[key],(key,row,e)
        for key in ("event_seq","epoch","input_seq","beat"):assert row[key]==cite[key],(key,row,cite)
        for key,pat in (("domain_alias",r"D[1-9][0-9]*"),("channel_alias",r"C[1-9][0-9]*"),("field_alias",r"F[1-9][0-9]*")):
            v=row[key]
            assert v is None or re.fullmatch(pat,v),row
    outbound=json.dumps(projection,ensure_ascii=False)
    for secret in (source["project"],source["log"],source["run"],source["task"],source["seed"],
                   "rsp_data","clocking_1step"):
        # Raw bit values may contain a short decimal seed spelling; never
        # infer a leak from that coincidental substring. Structural fields
        # above prohibit run/seed/file/real names by definition.
        if len(secret)>5:assert secret not in outbound,(secret,outbound)

def verified(report,source,selected,rows):
    assert report["schema"]=="svut.ai.diagnosis.v1" and report["state"]=="verified",report
    assert report["formal_signoff"] is False and report["read_only"] is True,report
    raw=Path(source["log"]);expected=source["log_sha256"]
    scope=report["scope"]
    assert scope["run_id"]==source["run"] and scope["task_id"]==source["task"],scope
    assert scope["raw_sha256"]==expected==sha(raw),scope
    proof=Path(source["proof_args"][1]);original=json.loads(proof.read_text())
    assert scope["proof_sha256"]==sha(proof) and scope["original_audit"]==original["raw_audit"]["verdict"] and scope["qualification"]=="scenario_receipt_limited",scope
    assert scope["seed_raw"]==source["seed"],scope
    target=rows[selected][1];facts=report["facts"];assert 0<len(facts)<=64,facts
    seen=set();found=False
    for fact in facts:
        assert re.fullmatch(r"[0-9a-f]{64}",fact["id"]) and fact["id"] not in seen,fact
        seen.add(fact["id"]);assert fact["classification"]=="fact",fact
        cite=fact["citation"];seq=cite["event_seq"];assert isinstance(seq,str) and seq in rows,cite
        number,actual=rows[seq]
        for key,value in citation_fields(actual).items():assert cite[key]==value,(key,cite,actual)
        assert cite["line"]==str(number) and cite["raw_sha256"]==expected,cite
        rel=Path(cite["relative_file"])
        assert not rel.is_absolute() and ".." not in rel.parts and rel.name==raw.name,cite
        e=fact["event"]
        assert e["kind"]==actual["event"] and e["result"]==actual["result"],fact
        for key,src in (("tick","tick"),("sim_time_fs","sim_time_fs"),("width","width"),
                        ("expected","expected"),("actual","actual"),("mask","compare_mask")):
            assert e[key]==norm(actual[src],src),(key,e,actual)
        if seq==selected:found=True
        else:
            # Identity linking is D04, not generic chronological vicinity.
            assert target["input_seq"] is not None and all(actual[k]==target[k] for k in
                   ("run_id","task_id","domain","epoch","channel","input_seq")), (target,actual)
            assert actual["beat"]==target["beat"] or actual["beat"] is None, (target,actual)
    assert found,"exact originally selected event missing"
    for prop,classification,status in (("hypotheses","hypothesis","unverified"),("suggestions","suggestion","recommended")):
        assert isinstance(report[prop],list),report
        for row in report[prop]:
            assert row["classification"]==classification and row["status"]==status,row
            assert row["citation_ids"] and set(row["citation_ids"])<=seen,row
            assert isinstance(row["text"],str) and len(row["text"])<=2048,row
    if target["result"] in FAILURE:
        assert report["hypotheses"] and report["suggestions"],report
    projection_gate(report,source)

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("cli",type=Path);ap.add_argument("fixture",type=Path)
    ap.add_argument("--evidence",type=Path,required=True)
    ap.add_argument("--baseline-only",action="store_true")
    a=ap.parse_args()
    cli=a.cli.resolve();fixture=json.loads(a.fixture.read_text());source=fixture["scenario"]
    project=Path(source["project"]);raw=Path(source["log"]);proof=Path(source["proof_args"][1]);sim=Path(source["simulator"])
    assert source["proof_args"][0]=="--receipt" and sha(raw)==source["log_sha256"]
    assert source["seed"]=="00042" and sim.is_file()
    a.evidence.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="m02-",dir=a.evidence.resolve()))
    frozen_project=snapshot(project)
    frozen_files={p:(sha(p),p.stat().st_mtime_ns) for p in (raw,proof,sim)}
    rows=raw_events(raw)
    selected=next(seq for seq,(_,j)in rows.items() if j["event"]=="COMPARE" and j["result"]=="MATCH")
    def unchanged():
        assert snapshot(project)==frozen_project,"M02 rewrote original project"
        assert {p:(sha(p),p.stat().st_mtime_ns)for p in frozen_files}==frozen_files,"M02 rewrote original evidence/binary"
    def command(args,label,ok=None):
        args=list(map(str,args))
        p=subprocess.run(args,cwd=work,capture_output=True,text=True,timeout=120)
        (work/(label+".command.log")).write_text("COMMAND "+repr(args)+"\nEXIT "+str(p.returncode)+"\n"+p.stdout+p.stderr,encoding="utf-8")
        if ok is not None:assert (p.returncode==0)==ok,(label,p.returncode,p.stdout,p.stderr)
        return p
    def diagnose(src,seq,label,ok=True,selector=None):
        args=[cli,"ai","diagnose",src["project"],"--log",src["log"],"--run",src["run"],
              "--task",src["task"],"--log-sha256",src["log_sha256"],*src["proof_args"],"--event-seq",seq]
        if selector is not None:
            sel=work/(label+".selector.json");put(sel,selector);args+=["--selector",sel]
        p=command(args,label,ok)
        j=json.loads(p.stdout)
        put(work/(label+".report.json"),j)
        if not ok:
            assert j["schema"]=="svut.ai.diagnosis.v1" and j["state"] in {"unavailable","invalid"} and j["facts"]==[],(label,j)
            assert j["reason"] and j["formal_signoff"] is False,j
            # No unsupported claim survives an invalid/missing proof.
            assert not j["hypotheses"] or all(x["status"]=="unverified" for x in j["hypotheses"]),j
        unchanged()
        return j
    # Actual old accepted CLI fails here because M02 route is absent, not
    # because generated evidence is fake or build failed. No extra simulation
    # is run until the first real query succeeds.
    if a.baseline_only:
        args=[cli,"ai","diagnose",source["project"],"--log",source["log"],"--run",source["run"],
              "--task",source["task"],"--log-sha256",source["log_sha256"],*source["proof_args"],"--event-seq",selected]
        p=command(args,"baseline")
        unchanged()
        assert p.returncode==0,(p.returncode,p.stderr)
        return
    # Invalid grammar is a controlled diagnostic reply, not abort or a
    # partially parsed query. Keep precise zero-fact JSON and rc2.
    for label,args in [
        ("invalid_cli_missing_project",[cli,"ai","diagnose"]),
        ("invalid_cli_missing_value",[cli,"ai","diagnose",project,"--log"]),
        ("invalid_cli_duplicate_arg",[cli,"ai","diagnose",project,"--run",source["run"],"--run","duplicate"]),
        ("invalid_cli_unknown_arg",[cli,"ai","diagnose",project,"--unknown","value"])]:
        p=command(args,label);assert p.returncode==2,(label,p.returncode,p.stdout,p.stderr)
        j=json.loads(p.stdout)
        assert j["schema"]=="svut.ai.diagnosis.v1" and j["state"]=="invalid" and j["facts"]==[] and j["reason"] and j["formal_signoff"] is False,j
        unchanged()
    normal=diagnose(source,selected,"actual_verified_match")
    verified(normal,source,selected,rows)
    same=diagnose(source,selected,"same_query_exact_selector",selector=citation_fields(rows[selected][1]))
    verified(same,source,selected,rows)
    assert [f["id"] for f in normal["facts"]]==[f["id"] for f in same["facts"]]
    wrong=citation_fields(rows[selected][1]);wrong["beat"]="999999"
    diagnose(source,selected,"wrong_selected_beat",False,selector=wrong)
    wrong=citation_fields(rows[selected][1]);wrong["domain"]="foreign_domain"
    diagnose(source,selected,"wrong_selected_domain",False,selector=wrong)
    diagnose(source,"9999999999999999999","missing_original_event",False)
    for label,key,value in [("wrong_run","run","foreign_run"),("wrong_task","task","tc_sanity_42"),
                            ("wrong_expected_digest","log_sha256","0"*64),("no_original_proof","proof_args",[])]:
        changed=copy.deepcopy(source);changed[key]=value;diagnose(changed,selected,label,False)
    malformed=work/"wrong-receipt.json";r=json.loads(proof.read_text());r["run_id"]="foreign_run";put(malformed,r)
    changed=copy.deepcopy(source);changed["proof_args"]=["--receipt",str(malformed)]
    diagnose(changed,selected,"invalid_original_receipt",False)
    # A previously retained detached real log is NOT the verified original
    # selected scenario even if the caller knows its SHA.
    detached=fixture.copy();assert not detached["proof_args"]
    seq=next(iter(raw_events(Path(detached["log"]))))
    diagnose(detached,seq,"detached_real_log_no_proof",False)

    # Copy only the existing original raw log+receipt into isolated staging,
    # and mutate bytes with the *same* length, mtime, basename, original SHA.
    # Never overwrite the authentic fixture or its proof.
    replacement=work/"replacement";replacement.mkdir();copy_log=replacement/raw.name;copy_proof=replacement/proof.name
    shutil.copy2(raw,copy_log);shutil.copy2(proof,copy_proof)
    old=copy_log.read_bytes();assert b'"result":"MATCH"' in old or b'"result": "MATCH"' in old
    prefix=b'"result":"MATCH"' if b'"result":"MATCH"' in old else b'"result": "MATCH"'
    mutant=old.replace(prefix,prefix.replace(b"MATCH",b"DIFF "),1);assert len(mutant)==len(old) and mutant!=old
    time=copy_log.stat();copy_log.write_bytes(mutant);os.utime(copy_log,ns=(time.st_atime_ns,time.st_mtime_ns))
    assert copy_log.stat().st_mtime_ns==time.st_mtime_ns and copy_log.stat().st_size==len(old)
    changed=dict(source,log=str(copy_log),proof_args=["--receipt",str(copy_proof)])
    bad=diagnose(changed,selected,"same_size_same_mtime_tamper",False)
    assert any(x in bad["reason"].lower() for x in ("digest","sha","hash","changed","摘要","变更")),bad
    copy_log.write_bytes(old)
    original_rows=old.splitlines(keepends=True);event=next(x for x in original_rows if x.startswith(TAG))
    copy_log.write_bytes(old+event)
    # Caller can recalculate a changed file hash, but unchanged producer
    # receipt never authorizes duplicate/replaced event stream bytes.
    changed["log_sha256"]=sha(copy_log)
    diagnose(changed,selected,"duplicate_row_rehash_not_proof",False)
    lines=[x for x in original_rows if not x.startswith(b"[SVUT_EVENTS_END_V2]")]
    copy_log.write_bytes(b"".join(lines));changed["log_sha256"]=sha(copy_log)
    diagnose(changed,selected,"missing_end_rehash_not_proof",False)

    # Create one real independent missing-check failure from W42 actual
    # reviewed RM (which intentionally does not check req_data>60). Real
    # DUT simulation produces the receipt and raw E03, not handwritten
    # event rows. Use a new scenario and exact raw seed preserving zeros.
    stimulus=work/"missing-check.stim";bundle=work/"missing-check-bundle";receipt=work/"missing-check-receipt.json"
    stimulus.write_text("events=1 budget=64\nset pin.rsp_ready=1\nset pin.unused=0\nsend timeout=8 pin.req_data=63\nawait complete=1 timeout=8\ndelay ticks=2\n",encoding="utf-8")
    command([cli,"scenario",stimulus,"--project",project,"--seed","00073","-o",bundle],"actual_failure_generate",True)
    execution=command([cli,"scenario","run",project,bundle,"--sim",sim,"--case","tc_sanity","--audit",receipt],"actual_failure_run")
    assert receipt.is_file(),(execution.returncode,execution.stdout,execution.stderr)
    jr=json.loads(receipt.read_text());failed_log=receipt.parent/jr["capture_file"]
    assert jr["raw_log_verified"] and sha(failed_log)==jr["capture_sha256"] and jr["scenario_seed"]=="00073",jr
    assert jr["raw_audit"]["verdict"]!="COMPLETE" and not jr["judgment"]["formal_pass"],jr
    failed=dict(source,log=str(failed_log),run=jr["run_id"],task=jr["task_id"],
                log_sha256=jr["capture_sha256"],proof_args=["--receipt",str(receipt)],seed="00073")
    actual=raw_events(failed_log)
    fail_seq=next(seq for seq,(_,e) in actual.items() if e["result"] in FAILURE)
    observed=diagnose(failed,fail_seq,"actual_missing_check_failure")
    verified(observed,failed,fail_seq,actual)
    for seq,(_,e) in actual.items():
        if e["result"] in FAILURE and (e["tick"] is None or e["sim_time_fs"] is None):
            known=diagnose(failed,seq,"actual_missing_time")
            verified(known,failed,seq,actual)
            break
    unchanged()
    print("M02 actual selected evidence / proof rejection / real failed run PASS",work,flush=True)

if __name__=="__main__":
    main()
