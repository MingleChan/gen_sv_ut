"""M04 test-first. Real C02/C03 evidence (retained prior actual fixtures) and
new actual C05 native before/after RTL runs. The suggestion engine may not
change a source, run a case, inflate counts, or infer functional/source links.
"""
import argparse
import copy
import hashlib
import json
import os
import shutil
from pathlib import Path
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[2]
from coverage_gap_code_actual import DUT, BENCH

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def put(p,j):Path(p).write_text(json.dumps(j,indent=2)+"\n",encoding="utf8")
def load(p):return json.loads(Path(p).read_text(encoding="utf8"))
def seal_fields(j,key):
    material=copy.deepcopy(j);material.pop(key,None)
    j[key]=hashlib.sha256(json.dumps(material,sort_keys=True,separators=(",",":"),ensure_ascii=False).encode("utf8")).hexdigest()
def mutated_receipt(original,work,label,modify):
    # Keep genuine physical capture bytes untouched, never make synthetic
    # event/hit records. Mutate only copied run provenance, and recompute
    # its structural seal so rejection exercises trust, not damaged JSON.
    r=load(original);raw=Path(original).parent/r["capture_file"]
    out=work/label;out.mkdir()
    shutil.copyfile(raw,out/raw.name);assert sha(out/raw.name)==r["capture_sha256"]
    proof=r["trustIdentity"];proof["verified"]=False
    modify(r,proof)
    seal_fields(proof["origin"],"version")
    seal_fields(proof,"proof_sha256")
    result=out/Path(original).name;put(result,r);return result
def tree(paths):return {str(p):sha(p) for p in paths}
def cmd(work,argv,label,ok=True,timeout=120,env=None):
    p=subprocess.run([str(v) for v in argv],cwd=work,text=True,capture_output=True,timeout=timeout,env=env)
    (work/(label+".command.log")).write_text("COMMAND: "+repr(list(map(str,argv)))+"\nEXIT:"+str(p.returncode)+"\n"+p.stdout+"\n"+p.stderr)
    assert (p.returncode==0 if ok else p.returncode>0),(label,p.returncode,p.stdout[-3000:],p.stderr[-6000:])
    return p

def receipt(path):
    p=Path(path);data=load(p)
    raw=p.parent/data["capture_file"]
    assert sha(raw)==data["capture_sha256"] and data["raw_log_verified"]
    return dict(log=str(raw.resolve()),log_sha256=sha(raw),receipt=str(p.resolve()),receipt_sha256=sha(p),
                run=data["run_id"],task=data["task_id"],mappings=[])

def app(bundle,proof=None,code=False):
    bundle=Path(bundle)
    a=dict(bundle=str(bundle.resolve()),application_file_sha256=sha(bundle/"gap.applied.json"))
    if proof is not None:
        k="code_snapshot" if code else "receipt"
        a[k]=str(Path(proof).resolve());a[k+"_sha256"]=sha(proof)
    return a

def inspect(cli,work,project,req,label,ok=True,env=None):
    file=work/(label+".json");put(file,req)
    run=cmd(work,[cli,"ai","coverage-suggestions","inspect",project,file],label,ok=ok,env=env)
    if not ok:return None,file
    doc=json.loads(run.stdout)
    assert doc["schema"]=="svut.ai.coverage.suggestions.v1" and doc["formal_signoff"] is False
    assert len(doc["report_sha256"])==64
    assert len({item["id"] for item in doc["items"]})==len(doc["items"])
    assert all(len(item["id"])==64 for item in doc["items"])
    assert not any(item.get("counts_as_new_coverage",False) for item in doc["items"])
    return doc,file

def reject_or_block(cli,work,project,req,label):
    file=work/(label+".json");put(file,req)
    p=subprocess.run([str(cli),"ai","coverage-suggestions","inspect",str(project),str(file)],
                     cwd=work,text=True,capture_output=True,timeout=120)
    (work/(label+".command.log")).write_text(str(p.returncode)+"\n"+p.stdout+"\n"+p.stderr)
    assert p.returncode>=0,(label,p.returncode,p.stderr)
    if p.returncode==0:
        data=json.loads(p.stdout)
        assert all(not x.get("suggestible",False) and x["state"]!="ACTUAL_HIT" for x in data["items"]),data
    return p

def find_functional(report,bin_id,column="verified"):
    found=[x for x in report["items"] if x["kind"]=="functional" and x["target"]["bin_id"]==bin_id and x["target"]["column"]==column]
    assert len(found)==1,(bin_id,column,report)
    return found[0]

def find_code(report,p):
    found=[x for x in report["items"] if x["kind"]=="code" and x["target"]["source_id"]==p["source_id"] and
        x["target"]["point_id"]==p["point_id"] and x["target"]["instance"]==p["instance"] and x["target"]["metric"]==p["metric"] and x["target"]["line"]==p["line"]]
    assert len(found)==1,(p,report)
    return found[0]

def preview(cli,work,project,req_file,report,item,label,ok=True,digest=None):
    proc=cmd(work,[cli,"ai","coverage-suggestions","preview",project,req_file,"--id",item["id"],
                   "--expect-report",digest or report["report_sha256"]],label,ok)
    if not ok:return None
    j=json.loads(proc.stdout);assert j["schema"]=="svut.coverage.gap.draft.v1" and j["formal_signoff"] is False
    return j

def functional(args,work):
    # Existing genuine C03 output contains original exact C02 receipt plus
    # real applied candidate, a genuine hit, a valid executed miss and a
    # distinct same-layout application. No baseline simulator build needed.
    original=args.functional_evidence.resolve()
    applied=original/"applied";draft=load(applied/"gap.draft.json")
    project=Path(draft["project"]);doc=load(project/"svut.project.json")
    request=draft["request"];assert request["kind"]=="functional" and request["bin"]=="disjoint_cross"
    base=receipt(request["receipt"])
    assert base["log_sha256"]==request["log_sha256"] and base["run"]==request["run"] and base["task"]==request["task"]
    rtl_entry=next(r for r in doc["sources"] if r["id"]==doc["dut"]["source_id"])
    rtl=(project/rtl_entry["path"]).resolve()
    assert sha(rtl)==rtl_entry["sha256"]
    frozen_paths=[project/"svut.project.json",project/".ut-state.json",rtl,project/"tb/env/dut_rm.sv",
                  Path(base["log"]),Path(base["receipt"]),applied/"gap.draft.json",applied/"gap.applied.json",
                  original/"target_actual_run.json",original/"unverified_actual_run.json"]
    frozen=tree(frozen_paths)
    analyze=[args.cli,"coverage","analyze",project,base["log"],"--run",base["run"],"--task",base["task"],
             "--log-sha256",base["log_sha256"],"--receipt",base["receipt"]]
    baseline=json.loads(cmd(work,analyze,"actual_c02_before").stdout)
    assert baseline["evidence"]["qualification"]=="scenario_receipt_limited" and baseline["evidence"]["original_audit"]=="COMPLETE"
    bins={b["id"]:b for b in baseline["points"]}
    assert bins["disjoint_cross"]["verified"]["hits"]==0 and bins["never"]["verified"]["hits"]==0
    covered=next(x["id"] for x in baseline["points"] if x["in_denominator"] and x["verified"]["covered"] is True)
    target_receipt=original/"target_actual_run.json";miss_receipt=original/"unverified_actual_run.json"
    hit=json.loads(cmd(work,[args.cli,"coverage","gap","verify",project,applied,"--receipt",target_receipt],"actual_c03_original_hit").stdout)
    miss=json.loads(cmd(work,[args.cli,"coverage","gap","verify",project,original/"unverified-applied","--receipt",miss_receipt],"actual_c03_original_miss").stdout)
    assert hit["status"]=="CLOSED" and hit["actual_hits"]>=1
    assert miss["status"]=="OPEN" and miss["actual_hits"]==0 and miss["stimulated_hits"]>=1

    # Explicit reviewed baseline text (test-selected comparison, NOT an
    # independently measured historic revision) and actual current RTL bytes.
    # Real source delta must include the changed line, not fabricated line
    # numbers from a filename or signal-name similarity.
    current=rtl.read_text(encoding="utf8");assert current.count("wait_count>=3")==1
    before=work/"reviewed-before.sv";before.write_text(current.replace("wait_count>=3","wait_count>=2",1),encoding="utf8")
    line=next(n for n,t in enumerate(current.splitlines(),1) if "wait_count>=3" in t)
    mapping=lambda bid:dict(bin_id=bid,column="verified",source_id=rtl_entry["id"],source_sha256=sha(rtl),line=line,
                            kind="reviewed_mapping",reason="explicit reviewed relation to changed request gate, not proof of reachability")
    base["mappings"]=[mapping("disjoint_cross"),mapping("never"),mapping(covered)]
    change=dict(source_id=rtl_entry["id"],before_path=str(before),before_sha256=sha(before),current_sha256=sha(rtl))
    req=dict(schema="svut.ai.coverage.request.v1",seed="00043",changes=[change],functional=[base],code=[],applications=[])
    report,file=inspect(args.cli,work,project,req,"initial_suggestions")
    t=find_functional(report,"disjoint_cross");n=find_functional(report,"never");old=find_functional(report,covered)
    assert t["state"]==n["state"]=="CANDIDATE" and t["suggestible"] and n["suggestible"],report
    assert old["state"]=="ALREADY_COVERED" and not old["suggestible"],old
    # The current process must freeze the same environment material as
    # the real original scenario launch. No events/receipt are fabricated:
    # use the original proof unchanged with a scoped child-only change to
    # actual compilation settings or runtime library search context.
    parent_env=os.environ.copy()
    for var,extra in (("DEFINES"," SVUT_M04_INTENTIONAL_ENV_DRIFT"),
                      ("LD_LIBRARY_PATH",os.pathsep+str(work/"unavailable-library-context"))):
        changed_env=dict(parent_env)
        changed_env[var]=changed_env.get(var,"")+extra
        inspect(args.cli,work,project,req,"actual_context_"+var+"_changed",False,env=changed_env)
    assert dict(os.environ)==parent_env
    restored,_=inspect(args.cli,work,project,req,"actual_context_restored")
    assert restored==report,"original live context must remain admissible after scoped child-only drift"
    assert t["diff_refs"] and t["existing_checks"] and t["evidence_refs"],t
    assert t["c03_request"] and t["c03_request"]["bin"]=="disjoint_cross" and t["c03_request"]["seed"]=="00043"
    draft2=preview(args.cli,work,project,file,report,t,"explicit_existing_c03_preview")
    assert draft2["status"]=="READY" and draft2["gap_state"]=="OPEN" and draft2["layout"]==draft["layout"]
    preview(args.cli,work,project,file,report,t,"wrong_report_digest",False,"0"*64)
    # Duplicated receipt/reference and requested seed spelling do not create
    # new semantic coverage points. Evidence references remain exact.
    duplicate=copy.deepcopy(req);duplicate["functional"].append(copy.deepcopy(base))
    dup,_=inspect(args.cli,work,project,duplicate,"duplicate_actual_input")
    assert {i["id"] for i in dup["items"]}=={i["id"] for i in report["items"]}
    changed_seed=copy.deepcopy(req);changed_seed["seed"]="000043"
    seedreport,_=inspect(args.cli,work,project,changed_seed,"raw_seed_spelling")
    assert find_functional(seedreport,"disjoint_cross")["id"]==t["id"]
    # Without explicit source mapping a functional coverage point cannot be
    # inferred to correspond to an RTL hunk. Not an actionable suggestion.
    no_mapping=copy.deepcopy(req);no_mapping["functional"][0]["mappings"]=[]
    nomap,_=inspect(args.cli,work,project,no_mapping,"no_invented_functional_mapping")
    assert not any(x["suggestible"] for x in nomap["items"]),nomap
    # M02 exact original fact source: rederive from the same real original
    # E03 stream and receipt, not a saved/editable diagnosis JSON. The RTL
    # hunk association is still explicitly reviewed by the user.
    erows=[json.loads(line.split(" ",1)[1]) for line in Path(base["log"]).read_text().splitlines() if line.startswith("[SVUT_EVENT_V2] ")]
    event=next(r for r in erows if r["event"]=="ACCEPT")
    diagnosis=json.loads(cmd(work,[args.cli,"ai","diagnose",project,"--log",base["log"],"--run",base["run"],"--task",base["task"],
        "--log-sha256",base["log_sha256"],"--receipt",base["receipt"],"--event-seq",str(event["event_seq"])],"actual_M02_original_fact").stdout)
    assert diagnosis["state"]=="verified" and diagnosis["selected_fact_id"]
    fact_req=copy.deepcopy(req)
    fact_req["functional"][0]["mappings"][0].update(kind="m02_fact_mapping",fact_id=diagnosis["selected_fact_id"],
        event_seq=str(event["event_seq"]),reason="reviewed change association to exact original diagnostic fact; not reachability proof")
    related,_=inspect(args.cli,work,project,fact_req,"actual_M02_fact_and_reviewed_RTL_relation")
    fact_item=find_functional(related,"disjoint_cross")
    assert fact_item["id"]==t["id"] and any(isinstance(e.get("m02_fact"),dict) and e["m02_fact"]["id"]==diagnosis["selected_fact_id"] for e in fact_item["evidence_refs"])
    wrong_fact=copy.deepcopy(fact_req);wrong_fact["functional"][0]["mappings"][0]["fact_id"]="0"*64
    reject_or_block(args.cli,work,project,wrong_fact,"forged_M02_fact_id")
    # A valid existing C03 approval alone is not execution evidence.
    staged=copy.deepcopy(req);staged["applications"]=[app(applied),app(original/"unverified-applied")]
    s,_=inspect(args.cli,work,project,staged,"actual_application_but_not_selected_execution")
    assert find_functional(s,"disjoint_cross")["state"]=="APPLIED_NOT_EXECUTED"
    assert find_functional(s,"never")["state"]=="APPLIED_NOT_EXECUTED"
    # Real proof is verified by existing C03 logic (the result JSON is
    # deliberately not fed to M04). Missing verified check is not a hit.
    executed=copy.deepcopy(req);executed["applications"]=[app(applied,target_receipt),app(original/"unverified-applied",miss_receipt)]
    done,_=inspect(args.cli,work,project,executed,"actual_applications_hit_and_miss")
    assert find_functional(done,"disjoint_cross")["state"]=="ACTUAL_HIT"
    assert find_functional(done,"never")["state"]=="EXECUTED_NO_HIT"
    assert find_functional(done,"disjoint_cross")["id"]==t["id"]
    # Another real run of a distinct approved target, even same generated
    # layout / raw seed, cannot close the first application.
    wrong=copy.deepcopy(req);wrong["applications"]=[app(applied,original/"separately_applied_actual.json")]
    invalid,_=inspect(args.cli,work,project,wrong,"unrelated_actual_proof")
    assert find_functional(invalid,"disjoint_cross")["state"]=="UNVERIFIABLE"
    # Same current scope actual verified hit suppresses already covered
    # scenario independently of whether it is attributed to an application.
    both=copy.deepcopy(req);already=receipt(target_receipt);already["mappings"]=copy.deepcopy(base["mappings"])
    both["functional"].append(already)
    known,_=inspect(args.cli,work,project,both,"known_current_actual_hit")
    assert find_functional(known,"disjoint_cross")["state"]=="ALREADY_COVERED"
    assert find_functional(known,"disjoint_cross")["id"]==t["id"]
    # Real baseline and target physical log bytes are retained. A receipt
    # with an admissible structural U04 seal is not necessarily stable.
    # The known-current and C03 application paths must both refuse to
    # attribute those real hits to a changed/unstable original context.
    def wrong_project(r,p):
        p["origin"]["project_key"]="1"*64
        seal_fields(p["origin"],"version");p["finish_version"]=p["origin"]["version"]
    def wrong_tool_scope(r,p):
        p["origin"]["categories"]["tool"]="2"*64
        seal_fields(p["origin"],"version");p["finish_version"]=p["origin"]["version"]
    for label,modify in (
        ("unstable_finish_reason",lambda r,p:p.update(finish_reasons=["RTL changed during actual run"])),
        ("unstable_finish_version",lambda r,p:p.update(finish_version="0"*64)),
        ("foreign_project_path_key",wrong_project),
    ):
        altered=mutated_receipt(target_receipt,work,label,modify)
        # Independently confirm these exact raw bytes still carry the
        # producer's original observed hit in C02; M04 must reject the
        # inadmissible *attribution*, not pretend the physical hit vanished.
        altered_ref=receipt(altered);altered_ref["mappings"]=[mapping("disjoint_cross")]
        observed=json.loads(cmd(work,[args.cli,"coverage","analyze",project,altered_ref["log"],
            "--run",altered_ref["run"],"--task",altered_ref["task"],"--log-sha256",altered_ref["log_sha256"],
            "--receipt",altered_ref["receipt"]],label+"_actual_raw_analysis").stdout)
        assert observed["evidence"]["state"]=="complete" and next(x for x in observed["points"] if x["id"]=="disjoint_cross")["verified"]["covered"] is True
        in_scope=copy.deepcopy(req);in_scope["functional"].append(altered_ref)
        inspect(args.cli,work,project,in_scope,label+"_cannot_suppress_gap",False)
        closing=copy.deepcopy(req);closing["applications"]=[app(applied,altered)]
        blocked,_=inspect(args.cli,work,project,closing,label+"_cannot_close_application")
        assert find_functional(blocked,"disjoint_cross")["state"]=="UNVERIFIABLE",blocked
    # A stable but incompatible tool/backend identity may exist as a
    # distinct semantic scope but never suppress/close this selected gap.
    altered=mutated_receipt(target_receipt,work,"foreign_tool_scope",wrong_tool_scope)
    alt=receipt(altered);alt["mappings"]=[mapping("disjoint_cross")]
    two_scopes=copy.deepcopy(req);two_scopes["functional"].append(alt)
    separate,_=inspect(args.cli,work,project,two_scopes,"incompatible_tool_scopes_separate")
    selected=next(x for x in separate["items"] if x["id"]==t["id"])
    assert selected["state"]=="CANDIDATE" and selected["suggestible"]
    others=[x for x in separate["items"] if x["target"].get("bin_id")=="disjoint_cross" and x["id"]!=t["id"]]
    assert len(others)==1 and others[0]["state"]=="ALREADY_COVERED",separate
    closing=copy.deepcopy(req);closing["applications"]=[app(applied,altered)]
    blocked,_=inspect(args.cli,work,project,closing,"incompatible_tool_scope_cannot_close")
    assert find_functional(blocked,"disjoint_cross")["state"]=="UNVERIFIABLE",blocked
    for label,modify in [
        ("wrong_original_raw_sha",lambda x:x["functional"][0].update(log_sha256="0"*64)),
        ("wrong_original_receipt_sha",lambda x:x["functional"][0].update(receipt_sha256="0"*64)),
        ("stale_source_same_path",lambda x:x["changes"][0].update(current_sha256="0"*64)),
        ("wrong_before_digest",lambda x:x["changes"][0].update(before_sha256="0"*64)),
        ("duplicate_source_alias",lambda x:x["changes"].append(copy.deepcopy(x["changes"][0]))),
        ("wrong_mapped_source",lambda x:[m.update(source_sha256="0"*64) for m in x["functional"][0]["mappings"]]),
    ]:
        bad=copy.deepcopy(req);modify(bad);reject_or_block(args.cli,work,project,bad,label)
    aliased=work/"aliased_current_before.sv"
    try:
        aliased.hardlink_to(rtl)
        alias=copy.deepcopy(req);alias["changes"][0].update(before_path=str(aliased),before_sha256=sha(aliased))
        reject_or_block(args.cli,work,project,alias,"hardlink_aliased_current_source")
    except OSError:
        print("actual hardlink filesystem unavailable; alias negative not run",flush=True)
    after=json.loads(cmd(work,analyze,"actual_c02_after_suggestions").stdout)
    assert after==baseline and tree(frozen_paths)==frozen,"suggestion route changed real original source/proof/count"
    put(work/"ui-fixture.json",{"project":str(project),"request":str(file),"target_id":t["id"],"source_id":rtl_entry["id"],
                              "covered_request":str(work/"known_current_actual_hit.json"),
                              "draft_digest":draft2["review_digest"],"seed":"00043"})
    print("M04 actual functional C02/C03 current source/explicit hunk, dedup, covered, staged, executed-miss, genuine-hit, unrelated and stale gates PASS",flush=True)

def code_actual(args,work):
    assert args.verilator and args.coverage_tool
    # Two separately elaborated genuine RTL revisions. The explicit old to
    # current source map is the only relation; old point IDs/source/project
    # scope cannot become a current point, even same module/line.
    rtl0=work/"before.sv";rtl1=work/"current.sv"
    rtl0.write_text(DUT.replace("data_i==8'd5","data_i==8'd6"),encoding="utf8")
    rtl1.write_text(DUT,encoding="utf8")
    bench=work/"baseline.sv";bench.write_text(BENCH,encoding="utf8")
    old_project=work/"old-project";project=work/"current-project"
    def create(src,root,label):
        return json.loads(cmd(work,[args.cli,"project-ir","create",src,root,"--clk","clk","--rst","rst_n"],label).stdout)
    old_doc=create(rtl0,old_project,"actual_old_project");doc=create(rtl1,project,"actual_current_project")
    source_id=doc["dut"]["source_id"];old_source=old_doc["dut"]["source_id"]
    def capture(root,bench,label):
        session=work/label
        plan=json.loads(cmd(work,[args.cli,"code-coverage","verilator-plan",root,bench,"--top","gap_code_tb",
            "--verilator",args.verilator,"--coverage-tool",args.coverage_tool,"--session",session],label+"_plan").stdout)
        cmd(work,[args.cli,"code-coverage","verilator-run",session,"--approve",plan["plan_sha256"]],label+"_actual",timeout=360)
        snap=session/"snapshot.json"
        view=json.loads(cmd(work,[args.cli,"code-coverage","inspect",root,snap],label+"_view").stdout)["snapshots"][0]
        assert view["native_evidence_state"]=="VERIFIED" and not view["formal_signoff"]
        return snap,view
    old,oldview=capture(old_project,bench,"actual_before")
    current,view=capture(project,bench,"actual_current")
    assert oldview["manifest"]["context_sha256"]!=view["manifest"]["context_sha256"]
    snap=load(current)
    target=next(p for p in snap["points"] if p["source_id"]==source_id and p["metric"]=="line" and p["line"]==4 and p["availability"]=="MEASURED" and int(p["count"])==0)
    hypo=work/"reviewed_hypothesis.json"
    put(hypo,dict(schema="svut.coverage.gap.hypothesis.v1",pins={"data_i":"00000101"},hold_ticks=3,
                  reason="explicit reviewed stimulus hypothesis from DUT specification; not learned from actual outputs"))
    h={k:target[k] for k in ("source_id","instance","metric","point_id","line")};h.update(hypothesis=str(hypo),hypothesis_sha256=sha(hypo))
    delta=dict(source_id=source_id,before_path=str(rtl0),before_sha256=sha(rtl0),current_sha256=sha(rtl1),
        before_project=str(old_project),before_snapshot=str(old),before_snapshot_sha256=sha(old),before_source_id=old_source)
    selected=dict(snapshot=str(current),snapshot_sha256=sha(current),hypotheses=[h])
    req=dict(schema="svut.ai.coverage.request.v1",seed="00051",changes=[delta],functional=[],code=[selected],applications=[])
    frozen_paths=[rtl0,rtl1,old,current,project/"svut.project.json",old_project/"svut.project.json"]
    frozen=tree(frozen_paths)
    report,file=inspect(args.cli,work,project,req,"actual_changed_code_gap")
    row=find_code(report,target)
    assert row["state"]=="CANDIDATE" and row["suggestible"] and row["diff_refs"],row
    c03=preview(args.cli,work,project,file,report,row,"actual_code_c03_preview")
    assert c03["status"]=="READY" and c03["code_probe"] and c03["gap_state"]=="OPEN"
    assert c03["source_ref"]["source_sha256"]==sha(rtl1)
    duplicate=copy.deepcopy(req);duplicate["code"].append(copy.deepcopy(selected))
    repeated,_=inspect(args.cli,work,project,duplicate,"duplicate_native_points_no_double_item")
    assert {r["id"] for r in repeated["items"]}=={r["id"] for r in report["items"]}
    nohyp=copy.deepcopy(req);nohyp["code"][0]["hypotheses"]=[]
    blocked,_=inspect(args.cli,work,project,nohyp,"no_code_reachability_guess")
    b=find_code(blocked,target);assert not b["suggestible"] or b["c03_request"] is None,b
    stale=copy.deepcopy(req);stale["code"]=[dict(snapshot=str(old),snapshot_sha256=sha(old),hypotheses=[])]
    reject_or_block(args.cli,work,project,stale,"old_original_snapshot_not_current")
    prior=rtl1.read_bytes();rtl1.write_text(DUT.replace("data_i==8'd5","data_i==8'd7"),encoding="utf8")
    try:reject_or_block(args.cli,work,project,req,"actual_same_path_same_line_stale_rtl")
    finally:rtl1.write_bytes(prior)
    wrong=copy.deepcopy(req);wrong["changes"][0]["before_snapshot_sha256"]="0"*64
    reject_or_block(args.cli,work,project,wrong,"tampered_old_native_reference")
    # Explicit human C03 apply; M04 never writes target or starts simulator.
    draft=work/"actual_code_draft.json";put(draft,c03);bundle=work/"applied-code"
    cmd(work,[args.cli,"coverage","gap","apply",project,draft,"--accept",c03["review_digest"],"--output",bundle],"explicit_human_apply")
    staged=copy.deepcopy(req);staged["applications"]=[app(bundle)]
    s,_=inspect(args.cli,work,project,staged,"code_applied_is_not_hit")
    assert find_code(s,target)["state"]=="APPLIED_NOT_EXECUTED"
    completed,newview=capture(project,bundle/"gap.code_probe.sv","actual_companion_hit")
    hit=json.loads(cmd(work,[args.cli,"coverage","gap","verify",project,bundle,"--code-snapshot",completed],"independent_actual_code_C03_verify").stdout)
    assert hit["status"]=="CLOSED" and int(hit["actual_hits"])>=int(target["threshold"])
    done=copy.deepcopy(req);done["applications"]=[app(bundle,completed,True)]
    final,_=inspect(args.cli,work,project,done,"code_actual_hit_verified")
    assert find_code(final,target)["state"]=="ACTUAL_HIT"
    known=copy.deepcopy(req);known["code"].append(dict(snapshot=str(completed),snapshot_sha256=sha(completed),hypotheses=[]))
    covered,_=inspect(args.cli,work,project,known,"already_covered_native_suppressed")
    assert find_code(covered,target)["state"]=="ALREADY_COVERED"
    wrong=copy.deepcopy(req);wrong["applications"]=[app(bundle,old,True)]
    wrongreport,_=inspect(args.cli,work,project,wrong,"old_native_result_not_this_application")
    assert find_code(wrongreport,target)["state"]=="UNVERIFIABLE"
    assert tree(frozen_paths)==frozen
    print("M04 actual before/current C05 RTL physical diff, exact measured point, dedup, stale/no-hypothesis, actual C03 companion hit and covered suppression PASS",flush=True)

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("cli",type=Path)
    group=p.add_mutually_exclusive_group(required=True)
    group.add_argument("--functional-evidence",type=Path);group.add_argument("--functional-index",type=Path)
    p.add_argument("--work",type=Path,required=True);p.add_argument("--ui-fixture",type=Path)
    p.add_argument("--verilator",type=Path);p.add_argument("--coverage-tool",type=Path);p.add_argument("--functional-only",action="store_true")
    args=p.parse_args();args.cli=args.cli.resolve();base=args.work.resolve();base.mkdir(parents=True,exist_ok=True)
    if args.functional_index:
        idx=load(args.functional_index)
        assert idx["schema"]=="svut.test.c03.fixture.v1"
        d=Path(idx["evidence_dir"])
        assert d.is_absolute() and d.is_dir() and not d.is_symlink() and d.resolve()==d
        approval=d/"applied/gap.applied.json"
        assert approval.is_file() and not approval.is_symlink() and sha(approval)==idx["application_sha256"]
        args.functional_evidence=d
    work=Path(tempfile.mkdtemp(prefix="m04-",dir=base));print("M04 evidence directory",work,flush=True)
    fw=work/"functional";fw.mkdir();functional(args,fw)
    if not args.functional_only:
        cw=work/"code";cw.mkdir();code_actual(args,cw)
        if args.ui_fixture:
            d=args.ui_fixture.resolve();assert d.parent.is_dir()
            staged=d.with_name(d.name+"."+work.name+".tmp")
            staged.write_bytes((fw/"ui-fixture.json").read_bytes());staged.replace(d)
if __name__=="__main__":main()
