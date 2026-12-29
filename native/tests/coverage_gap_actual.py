"""C03 test-first: real C02 uncovered cross -> reviewed S13 draft -> actual
physical DUT and F06 proof. No fixture pretends generated vectors are hits.
Requires the existing genuine W42 coverage fixture, no new simulator build.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("cli",type=Path);ap.add_argument("fixture",type=Path)
    ap.add_argument("--evidence",type=Path,required=True)
    ap.add_argument("--fixture-index",type=Path)
    a=ap.parse_args();cli=a.cli.resolve();f=json.loads(a.fixture.read_text())
    a.evidence.mkdir(parents=True,exist_ok=True);work=Path(tempfile.mkdtemp(prefix="c03-",dir=a.evidence.resolve()))
    print("C03 evidence",work,flush=True)
    source=f["scenario"];project=Path(source["project"]);raw=Path(source["log"]);binary=Path(f["simulator"])
    assert source["proof_args"][0]=="--receipt" and source["seed"]=="00042"
    baseline_receipt=Path(source["proof_args"][1])
    frozen_paths=[project/"svut.project.json",project/".ut-state.json",project/"tb/env/dut_txn.sv",
                  project/"tb/env/dut_monitor.sv",project/"tb/env/dut_scb.sv",
                  project/"tb/env/dut_rm.sv",raw,binary,baseline_receipt]
    frozen={str(p):sha(p)for p in frozen_paths}
    assert frozen[str(raw)]==source["log_sha256"]
    def put(path,text):path.write_text(text,encoding="utf-8")
    def run(argv,label,ok=True,timeout=120):
        argv=list(map(str,argv));r=subprocess.run(argv,cwd=work,text=True,capture_output=True,timeout=timeout)
        put(work/(label+".command.log"),"COMMAND: "+repr(argv)+"\nEXIT:"+str(r.returncode)+"\n"+r.stdout+"\n"+r.stderr)
        assert (r.returncode==0)==ok,(label,r.returncode,r.stdout[-5000:],r.stderr[-10000:])
        return r
    def unchanged():
        assert {str(p):sha(p)for p in frozen_paths}==frozen,"C03 modified original input/project/evidence"
    # This is a real existing S05 run, with original raw and receipt already
    # verified by C02. The requested cross wasn't hit. Do not manufacture
    # initial no-hit rows or substitute a generic random case.
    proof=["--run",source["run"],"--task",source["task"],"--log-sha256",source["log_sha256"],*source["proof_args"]]
    observed=json.loads(run([cli,"coverage","analyze",project,raw,*proof],"baseline_actual_analysis").stdout)
    assert observed["evidence"]["qualification"]=="scenario_receipt_limited" and observed["evidence"]["original_audit"]=="COMPLETE"
    assert not observed["formal_signoff"]
    initial={p["id"]:p for p in observed["points"]}
    assert initial["disjoint_cross"]["stimulated"]["hits"]==initial["disjoint_cross"]["verified"]["hits"]==0
    assert initial["never"]["stimulated"]["hits"]==initial["never"]["verified"]["hits"]==0
    def preview(bin,label,seed="00043",column="verified",extra=(),proven=proof,ok=True):
        r=run([cli,"coverage","gap","preview",project,"--log",raw,*proven,
            "--bin",bin,"--column",column,"--seed",seed,*extra],label,ok=ok)
        j=json.loads(r.stdout);assert j["schema"]=="svut.coverage.gap.draft.v1"
        unchanged();return j
    # Old W42 product red at actual C03 route after real C02 baseline passes.
    draft=preview("disjoint_cross","target_cross_preview")
    assert draft["status"]=="READY" and draft["gap_state"]=="OPEN" and draft["seed"]=="00043"
    assert draft["source_ref"]["bin_id"]=="disjoint_cross" and draft["source_ref"]["column"]=="verified"
    assert draft["source_ref"]["raw_sha256"]==source["log_sha256"]
    assert draft["source_ref"]["plan_sha256"]==observed["evidence"]["plan_sha256"]
    assert draft["source_ref"]["project_id"]==observed["evidence"]["project_id"]
    assert draft["source_ref"]["parameter_version"]==observed["evidence"]["parameter_version"]
    assert draft["source_ref"]["minimum_hits"]==1 and draft["source_ref"]["observed_hits"]==0
    assert draft["source"] and draft["diff"] and draft["layout"]["seed"]=="00043"
    assert len(draft["review_digest"])==64 and not draft["conflicts"]
    # Read-only preview must not allocate an output even if it can prepare
    # valid canonical S13 memory. A second identical request is deterministic.
    same=preview("disjoint_cross","target_cross_preview_again")
    assert same==draft
    assert not (work/"applied").exists()
    path=work/"draft.json";put(path,json.dumps(draft,indent=2))
    def apply(draft_file,digest,output,label,ok=True):
        r=run([cli,"coverage","gap","apply",project,draft_file,"--accept",digest,"--output",output],label,ok=ok)
        unchanged()
        if not ok:
            assert not output.exists()
            return None
        result=json.loads(r.stdout)
        assert result["status"]=="APPLIED" and result["gap_state"]=="OPEN"
        assert (output/"gap.draft.json").is_file()
        approval=json.loads((output/"gap.applied.json").read_text())
        assert approval["schema"]=="svut.coverage.gap.application.v1"
        assert approval["review_digest"]==digest and result["application_sha256"]==approval["application_sha256"]
        assert approval["files"]["gap.draft.json"]==sha(output/"gap.draft.json")
        return result
    apply(path,"0"*64,work/"bad-digest","wrong_review_digest",ok=False)
    forged=dict(draft,source=draft["source"]+"\n# unauthorized alteration\n")
    forged_file=work/"forged.json";put(forged_file,json.dumps(forged))
    apply(forged_file,draft["review_digest"],work/"forged-output","tampered_draft",ok=False)
    signed=work/"applied"
    result=apply(path,draft["review_digest"],signed,"explicit_apply")
    verified_layout=json.loads(run([cli,"scenario","verify",project,signed],"canonical_readback").stdout)
    assert verified_layout==draft["layout"]
    assert verified_layout["seed"]=="00043"
    # No successful draft or application can close the gap before real
    # execution. Supplying another valid actual receipt is still wrong.
    def check(bundle,receipt,label,ok=True):
        r=run([cli,"coverage","gap","verify",project,bundle,"--receipt",receipt],label,ok=ok)
        j=json.loads(r.stdout);assert j["schema"]=="svut.coverage.gap.result.v1" and not j["formal_signoff"]
        unchanged();return j
    wrong=check(signed,baseline_receipt,"wrong_prior_receipt",ok=False)
    assert wrong["status"]!="CLOSED",wrong
    def execute(bundle,label,ok):
        receipt=work/(label+".json")
        run([cli,"scenario","run",project,bundle,"--sim",binary,"--case","tc_sanity","--audit",receipt],label,ok=ok)
        actual=json.loads(receipt.read_text());log=receipt.parent/actual["capture_file"]
        assert sha(log)==actual["capture_sha256"] and actual["raw_log_verified"]
        assert actual["schedule"]["prefix_verified"] and actual["scenario_seed"]=="00043"
        assert actual["judgment"]["formal_pass"] is False
        assert actual["coverage_gap_application"]==json.loads((bundle/"gap.applied.json").read_text())
        return receipt,actual,log
    receipt,actual,log=execute(signed,"target_actual_run",True)
    covered=check(signed,receipt,"actual_gap_closure")
    assert covered["status"]=="CLOSED" and covered["actual_hits"]>=1
    assert covered["original_audit"]=="COMPLETE" and covered["raw_sha256"]==sha(log)
    assert covered["first"]["task_id"]==actual["task_id"] and covered["first"]["raw_sha256"]==sha(log)
    assert covered["seed"]=="00043" and covered["source_ref"]["bin_id"]=="disjoint_cross"
    # The same raw bin has two independent coverage targets. Both were
    # actually missed, and the candidate source/layout/seed are identical;
    # nevertheless approving the verified target cannot approve the other.
    alternate=preview("disjoint_cross","same_layout_distinct_stimulated_gap",column="stimulated")
    assert alternate["status"]=="READY" and alternate["source_ref"]["observed_hits"]==0
    assert alternate["layout"]==draft["layout"] and alternate["source"]==draft["source"]
    assert alternate["review_digest"]!=draft["review_digest"] and alternate["gap_id"]!=draft["gap_id"]
    applied_draft=signed/"gap.draft.json";original_draft_bytes=applied_draft.read_bytes()
    try:
        put(applied_draft,json.dumps(alternate,indent=2)+"\n")
        assert check(signed,receipt,"substituted_unapproved_distinct_gap",ok=False)["status"]!="CLOSED"
        denied=work/"unapproved_run.json"
        run([cli,"scenario","run",project,signed,"--sim",binary,"--case","tc_sanity","--audit",denied],
            "substituted_gap_run_refused",ok=False)
        assert not denied.exists() and not Path(str(denied)+".s05.log").exists()
    finally:
        applied_draft.write_bytes(original_draft_bytes)
    assert check(signed,receipt,"original_applied_target_still_valid")["status"]=="CLOSED"
    # An apply on another directory does not authorize this one's exact
    # original run, even if the source layout happens to be byte-identical.
    alternate_file=work/"alternate.json";put(alternate_file,json.dumps(alternate))
    other=work/"alternate-applied";apply(alternate_file,alternate["review_digest"],other,"independent_alternate_apply")
    approval_file=signed/"gap.applied.json";approval_bytes=approval_file.read_bytes()
    try:
        applied_draft.write_bytes((other/"gap.draft.json").read_bytes())
        approval_file.write_bytes((other/"gap.applied.json").read_bytes())
        assert check(signed,receipt,"different_application_directory_refused",ok=False)["status"]!="CLOSED"
    finally:
        applied_draft.write_bytes(original_draft_bytes);approval_file.write_bytes(approval_bytes)
    try:
        approval_file.unlink()
        assert check(signed,receipt,"missing_original_application_refused",ok=False)["status"]!="CLOSED"
        denied=work/"missing_approval_run.json"
        run([cli,"scenario","run",project,signed,"--sim",binary,"--case","tc_sanity","--audit",denied],
            "missing_application_run_refused",ok=False)
        assert not denied.exists()
    finally: approval_file.write_bytes(approval_bytes)
    # The same independently verified raw log plus an editable outer
    # receipt is not enough; it must have been bound to this approval.
    without=work/"missing_runtime_approval.json"
    lost=json.loads(receipt.read_text());del lost["coverage_gap_application"];put(without,json.dumps(lost))
    assert check(signed,without,"runtime_application_binding_missing",ok=False)["status"]!="CLOSED"
    assert check(signed,receipt,"exact_application_restored")["status"]=="CLOSED"
    # Real separately approved same-layout application B executes and may
    # close only B. An edited outer receipt claiming it ran under A cannot
    # change its original immutable U04 scenario category.
    other_receipt,other_actual,other_log=execute(other,"separately_applied_actual",True)
    assert check(other,other_receipt,"separately_applied_real_hit")["status"]=="CLOSED"
    assert other_actual["trustIdentity"]["origin"]["categories"]["scenario"]!=actual["trustIdentity"]["origin"]["categories"]["scenario"]
    mislabeled=work/"outer_application_swapped.json"
    other_actual["coverage_gap_application"]=json.loads(approval_bytes);put(mislabeled,json.dumps(other_actual))
    assert check(signed,mislabeled,"outer_application_must_match_launch_identity",ok=False)["status"]!="CLOSED"
    # Original baseline has uncovered value 128; actual DUT accepts it,
    # but genuinely independent RM disables output check for >60.
    d2=preview("never","unverified_target_preview")
    assert d2["status"]=="READY" and d2["gap_state"]=="OPEN"
    p2=work/"unverified-draft.json";put(p2,json.dumps(d2));b2=work/"unverified-applied"
    apply(p2,d2["review_digest"],b2,"unverified_target_apply")
    r2,j2,l2=execute(b2,"unverified_actual_run",False)
    assert j2["raw_audit"]["verdict"]=="FAIL"
    stayed=check(b2,r2,"unverified_target_stays_open")
    assert stayed["status"]=="OPEN" and stayed["actual_hits"]==0 and stayed["stimulated_hits"]>=1
    assert stayed["original_audit"]=="FAIL",stayed
    # Conjoin an explicitly reviewed conflicting exact input requirement.
    # This is demonstrably unsatisfiable at the same physical sample, not
    # a claim of a globally complete hardware reachability solver.
    conflict=work/"contradictory.json";put(conflict,json.dumps({"schema":"svut.coverage.gap.constraints.v1",
        "pins":{"req_data":"00000110"}}))
    impossible=preview("disjoint_cross","provable_conflict",extra=("--constraints",conflict))
    assert impossible["status"]=="UNSAT" and impossible["gap_state"]=="OPEN" and impossible["conflicts"]
    assert not impossible["source"] and impossible["layout"] is None
    # Ignore/illegal/waiver are not actionable normal uncovered points.
    for bin in ("ignored_abort","illegal_abort","waived_target"):
        rejected=preview(bin,"excluded_"+bin)
        assert rejected["status"]=="BLOCKED" and rejected["gap_state"]=="OPEN" and rejected["conflicts"]
        assert not rejected["source"]
    # A valid new artifact with an independently modified original receipt
    # cannot close anything, and a raw detached diagnostic log is not an
    # original run proof, even though we know its file SHA.
    bad_proof=work/"bad-proof.json";put(bad_proof,json.dumps(dict(json.loads(receipt.read_text()),capture_sha256="0"*64)))
    assert check(signed,bad_proof,"tampered_actual_receipt",ok=False)["status"]!="CLOSED"
    detached=preview("disjoint_cross","detached_not_authoritative",proven=proof[:-2],ok=False)
    assert detached["status"]!="READY"
    unchanged()
    if a.fixture_index:
        dest=a.fixture_index.resolve();tmp=dest.with_name(dest.name+".new")
        tmp.write_text(json.dumps({"schema":"svut.test.c03.fixture.v1","evidence_dir":str(work.resolve()),"application_sha256":sha(work/"applied/gap.applied.json")})+"\n")
        tmp.replace(dest)
    print("C03 actual target closes only after genuine S13/F06 hit; disabled check and conflicts remain OPEN; original proof/seed/source preserved",flush=True)

if __name__=="__main__":main()
