"""M03 test-first: independent confirmed arithmetic and exact generated F10.

No actual DUT output is used as a golden source. This independent DUT is
deliberately WRONG for the confirmed addition spec (XOR); generated boundary
expectations must still implement independent spec. Trajectories drive the
same production F10 candidate checker without DUT. Tests no-write before
explicit approval, actual syntax and non-vacuous positive + negative rules.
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
import sys
import tempfile

def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def put(path,obj):path.write_text(json.dumps(obj,ensure_ascii=False,indent=2)+"\n",encoding="utf-8")
def snapshot(p):
    return {str(x.relative_to(p)):(sha(x),x.stat().st_mtime_ns)
            for x in p.rglob("*") if x.is_file() and not x.is_symlink()}
ELASTIC={"mode":"ordered_untagged","request_valid":"req_valid","request_ready":"req_ready",
    "response_valid":"rsp_valid","response_ready":"rsp_ready","request_payload":["a","b"],"response_payload":["y"],
    "capacity":2,"wait_ready":8,"wait_available":8,"wait_consume":8}
OLD_RULES={"schema":"svut.sva.v1","rules":[{"kind":"CTRL_KNOWN","enabled":True}]}
NEW_KINDS=("RV_VALID_HOLD","DATA_STABLE")
DUT="""module wrong_alu(input logic clk,rst_n,req_valid,rsp_ready,
input logic {signedness}[{aw}-1:0] a,input logic {signedness}[{bw}-1:0] b,
output logic req_ready,rsp_valid,output logic {signedness}[{aw}-1:0] y);
assign req_ready=!rsp_valid||rsp_ready;
always @(posedge clk or negedge rst_n)begin
  if(!rst_n)begin rsp_valid<=0;y<=0;end
  else begin
    if(rsp_valid&&rsp_ready)rsp_valid<=0;
    if(req_valid&&req_ready)begin rsp_valid<=1;y<=a ^ b;end
  end
end
endmodule
"""

def bits(n,width):return format(n&((1<<width)-1),f"0{width}b")

def pin_rows(ids,aw,bw,variant):
    def row(reset,valid,ready,aval,bval,rvalid,rready,result):
        return {"pins":{ids["rst_n"]:str(reset),ids["req_valid"]:str(valid),ids["req_ready"]:str(ready),
                        ids["a"]:bits(aval,aw),ids["b"]:bits(bval,bw),ids["rsp_valid"]:str(rvalid),
                        ids["rsp_ready"]:str(rready),ids["y"]:bits(result,aw)}}
    x=[row(0,0,0,0,0,0,0,0),row(1,1,0,1,2,1,0,3)]
    if variant=="healthy":
        x+=[row(1,1,0,1,2,1,0,3),row(1,1,1,1,2,1,1,3)]
    elif variant=="valid_drop":
        # Both previously held controls are actually withdrawn; payload
        # remains stable, so only the selected hold property shall fail.
        x+=[row(1,0,0,1,2,0,0,3)]
    elif variant=="data_change":
        # Both held payloads change without valid withdrawal.
        x+=[row(1,1,0,2,2,1,0,4),row(1,1,1,2,2,1,1,4)]
    else:raise AssertionError(variant)
    x+=[row(1,0,1,1,2,0,1,3)]
    return x

def expectations(variant):
    out=[]
    for kind in NEW_KINDS:
        for check in ("request","response"):
            fail=(kind=="RV_VALID_HOLD" and variant=="valid_drop")or(kind=="DATA_STABLE" and variant=="data_change")
            out.append({"kind":kind,"check":check,"result":"FAIL" if fail else "PASS"})
    return out

def confirmed_spec(ir,operator="add_unsigned_wrap",aw=8,bw=8,signed=False):
    ids={p["name"]:p["id"] for p in ir["ports"]}
    def binding(name,w):return {"port_id":ids[name],"width":w,"signed":signed}
    traj=[{"id":v,"expected":expectations(v),"samples":pin_rows(ids,aw,bw,v)}
          for v in ("healthy","valid_drop","data_change")]
    arithmetic={"operator":operator,"operand_a":binding("a",aw),"operand_b":binding("b",bw),
        "result":binding("y",aw),"fixed_inputs":{ids["rsp_ready"]:"1"},
        "divide_by_zero":None,"overflow":None}
    if operator=="divide_signed":
        arithmetic["divide_by_zero"]=bits(-1,aw)
        arithmetic["overflow"]=bits(-(1<<(aw-1)),aw)
    return {"schema":"svut.ai.spec.v1","seed":"00017","arithmetic":arithmetic,
        "rules":[{"kind":k,"enabled":True}for k in NEW_KINDS],"trajectories":traj}

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("cli",type=Path);ap.add_argument("iverilog",type=Path);ap.add_argument("vvp",type=Path)
    ap.add_argument("--python",type=Path,default=Path(sys.executable));ap.add_argument("--pyslang-dir",type=Path,required=True);ap.add_argument("--evidence",type=Path,required=True)
    ap.add_argument("--baseline-only",action="store_true")
    ap.add_argument("--ui-fixture",type=Path)
    a=ap.parse_args();cli=a.cli.resolve();iv=a.iverilog.resolve();vvp=a.vvp.resolve();python=a.python.resolve()
    a.evidence.mkdir(parents=True,exist_ok=True)
    work=Path(tempfile.mkdtemp(prefix="m03-",dir=a.evidence.resolve()))
    # Own test-local exact package tree, so stale/tamper cases never modify
    # the actual installed/site package used by other concurrent tests.
    module_dir=work/"selected-parser"
    shutil.copytree(a.pyslang_dir.resolve(),module_dir)
    tool_args=["--python",python,"--pyslang-dir",module_dir,"--iverilog",iv,"--vvp",vvp]
    def command(args,label,ok=None,timeout=180,env=None):
        args=list(map(str,args));p=subprocess.run(args,cwd=work,text=True,capture_output=True,timeout=timeout,env=env,errors="replace")
        (work/(label+".command.log")).write_text("COMMAND "+repr(args)+"\nEXIT "+str(p.returncode)+"\n"+p.stdout+p.stderr,encoding="utf-8")
        if ok is not None:assert (p.returncode==0)==ok,(label,p.returncode,p.stdout[-5000:],p.stderr[-10000:])
        return p
    def create(name,aw=8,bw=8,signed=False):
        f=work/name;f.mkdir();rtl=f/"wrong_alu.sv"
        rtl.write_text(DUT.format(aw=aw,bw=bw,signedness="signed " if signed else ""),encoding="utf-8")
        elastic=f/"elastic.json";put(elastic,ELASTIC)
        old=f/"assertions.json";put(old,OLD_RULES)
        project=f/"project"
        p=command([cli,"project-ir","create",rtl,project,"--clk","clk","--rst","rst_n",
                   "--elastic",elastic,"--assertions",old],name+"-generate",True)
        ir=json.loads(p.stdout)
        assert any(x.get("kind")=="CTRL_KNOWN" and x["enabled"] for x in ir["assertions"])
        # Named existing user assertions and RM must survive I05. These are
        # ordinary comments, never used to make any expected-value judgement.
        sa=project/"tb/sva/dut_sva.sv";rm=project/"tb/env/dut_rm.sv"
        old=sa.read_text();assert "// USER_CODE_BEGIN: assertions" in old
        sa.write_text(old.replace("// USER_CODE_BEGIN: assertions","// USER_CODE_BEGIN: assertions\n    // M03 KEEP_ORIGINAL_USER_SVA",1))
        assert "// USER_CODE_BEGIN: rm0" in rm.read_text()
        # Use the already accepted F10 managed transaction for an intentional
        # assertion-region edit, not generic workbench sync (which cannot
        # rewrite a managed F10 declaration). Golden bytes remain untouched.
        before_review=snapshot(project)
        review=json.loads(command([cli,"project-ir","assertions",project,f/"assertions.json"],name+"-review-user-region",True).stdout)
        assert snapshot(project)==before_review
        command([cli,"project-ir","assertions",project,f/"assertions.json","--accept",review["review_digest"]],name+"-accept-user-region",True)
        assert "M03 KEEP_ORIGINAL_USER_SVA" in sa.read_text()
        ir=json.loads((project/"svut.project.json").read_text())
        return project,rtl,ir
    project,rtl,ir=create("add")
    spec=confirmed_spec(ir)
    spec_path=work/"add.spec.json";put(spec_path,spec)
    baseline=snapshot(project)
    if a.baseline_only:
        p=command([cli,"ai","draft","plan",project,"--spec",spec_path,"--session",work/"baseline-session",*tool_args],"baseline")
        assert snapshot(project)==baseline
        assert p.returncode==0,(p.returncode,p.stderr)
        return

    def plan(proj,path,label,ok=True):
        before=snapshot(proj);session=work/(label+".review-session")
        p=command([cli,"ai","draft","plan",proj,"--spec",path,"--session",session,*tool_args],label+"-plan",ok)
        assert snapshot(proj)==before,(label,"plan changed project")
        if not ok:return session,None
        j=json.loads(p.stdout);put(work/(label+".plan.json"),j)
        assert j["state"]=="WAIT_SPEC_CONFIRMATION" and re.fullmatch(r"[0-9a-f]{64}",j["plan_sha256"]),j
        assert j["formal_signoff"] is False and not j.get("applied",False)
        return session,j
    def prepare(proj,session,digest,label,ok=True,tools=True,env=None):
        before=snapshot(proj)
        cmd=[cli,"ai","draft","prepare",session,"--confirm-spec",digest]
        if tools:cmd+=tool_args
        else:cmd+=["--iverilog",work/"missing-no-exec","--vvp",vvp,"--python",python,"--pyslang-dir",module_dir]
        p=command(cmd,label+"-prepare",ok,env=env)
        assert snapshot(proj)==before,(label,"prepare changed project")
        if not ok:return None
        j=json.loads(p.stdout);put(work/(label+".review.json"),j)
        assert j["state"]=="READY_FOR_REVIEW" and re.fullmatch(r"[0-9a-f]{64}",j["review_sha256"]),j
        assert j["formal_signoff"] is False and not j.get("applied",False),j
        assert j["validation"]["syntax"]["state"]=="PASS" and j["diff"],j
        assert j["validation"]["syntax"]["actual_import"]["package"]=="pyslang/__init__.py" and j["validation"]["syntax"]["pyslang_tree_sha256"]==j["tools"]["pyslang"]["tree_sha256"]
        v={r["id"]:r for r in j["validation"]["trajectories"]}
        for variant in ("healthy","valid_drop","data_change"):
            assert variant in v and v[variant]["verified"] is True,v
            for expectation in expectations(variant):
                found=next(c for c in v[variant]["checks"] if c["kind"]==expectation["kind"] and c["check"]==expectation["check"])
                assert found["applicable"]>0,found
                assert (found["violations"]>0)==(expectation["result"]=="FAIL"),(found,expectation)
        return j
    def action(proj,session,digest,label,operation,ok=True,destination=None):
        before=snapshot(proj)
        args=[cli,"ai","draft",operation,session,"--approve",digest]
        if destination is not None:args+=["--destination",destination]
        p=command(args,label,ok)
        if not ok or operation=="export-vectors":assert snapshot(proj)==before,(label,"unapproved or export modified project")
        if not ok:return
        j=json.loads(p.stdout)
        assert j["formal_signoff"] is False,j
        assert j["applied" if operation=="apply-assertions" else "exported"] is True,j
        return j
    def check_add(review):
        cases={x["label"]:x for x in review["boundary_cases"]}
        ids={p["name"]:p["id"]for p in ir["ports"]}
        # Handwritten arithmetic results from independently reviewed ADD.
        # DUT hardware is XOR, so FF+1 must NOT give FE.
        for name,aa,bb,yy in [("carry",255,1,0),("overflow_positive",127,1,128),("overflow_negative",128,255,127)]:
            case=cases[name];assert case["status"]=="READY",case
            assert case["inputs"][ids["a"]]==bits(aa,8) and case["inputs"][ids["b"]]==bits(bb,8),case
            assert case["expected"][ids["y"]]==bits(yy,8),case
        assert cases["carry"]["expected"][ids["y"]]!="11111110"
        return cases,ids
    # A fake ambient module/sitecustomize must not get executed. This
    # same environment is used for a real invalid retained user assertion
    # below; true L0 parser still rejects the invalid candidate.
    poison=work/"ambient-poison";poison.mkdir();marker=work/"ambient-executed"
    (poison/"sitecustomize.py").write_text("from pathlib import Path\nPath("+repr(str(marker))+").write_text('executed')\n")
    (poison/"pyslang.py").write_text("from pathlib import Path\nPath("+repr(str(marker))+").write_text('fake parser')\n")
    polluted=dict(os.environ,PYTHONPATH=str(poison))
    session,p=plan(project,spec_path,"independent_add")
    assert not (session/"draft.review.json").exists()
    # The existing spec approval does not authorize I05 source writes.
    action(project,session,p["plan_sha256"],"attempt_apply_without_validation","apply-assertions",False)
    prepare(project,session,"0"*64,"wrong_spec_confirmation",False)
    changed_path=dict(os.environ,PATH=os.environ.get("PATH","")+os.pathsep+str(work/"not-a-tool-location"))
    prepare(project,session,p["plan_sha256"],"changed_tool_resolution_context",False,env=changed_path)
    review=prepare(project,session,p["plan_sha256"],"exact_independent_spec",env=polluted)
    assert not marker.exists() and p["tools"]["pyslang"]==review["tools"]["pyslang"]
    cases,ids=check_add(review);digest=review["review_sha256"]
    assert digest!=p["plan_sha256"] and snapshot(project)==baseline
    assert any(r["kind"]=="CTRL_KNOWN" and r["enabled"] for r in review["assertions_config"]["rules"])
    new_artifact=work/"approved-add-bundle"
    action(project,session,"f"*64,"wrong_vector_review","export-vectors",False,new_artifact)
    assert not new_artifact.exists()
    action(project,session,digest,"explicit_export_vectors","export-vectors",True,new_artifact)
    layout=json.loads((new_artifact/"scenario.layout.json").read_text())
    assert layout["seed"]=="00017" and layout["compile_identity"]==ir["dut"]["compile_identity"],layout
    assert json.loads(command([cli,"scenario","verify",project,new_artifact],"verify_real_s13_bundle",True).stdout)==layout
    expected=json.loads((new_artifact/"draft.expected.json").read_text())
    assert expected["formal_signoff"] is False and expected["boundary_cases"]==review["boundary_cases"],expected
    memh=[int(x,16)for x in (new_artifact/"scenario.memh").read_text().splitlines()]
    program=(new_artifact/"scenario.program.memh").read_text().splitlines()
    send=[int(word[8:12],16)for word in program if word[:2].lower()=="02"]
    field={f["port_id"]:f for f in layout["fields"] if f.get("port_id")}
    assert len(send)==len([c for c in review["boundary_cases"] if c["status"]=="READY"])
    for index,case in zip(send,[c for c in review["boundary_cases"] if c["status"]=="READY"]):
        for port in ("a","b"):
            f=field[ids[port]];assert bits(memh[index]>>f["offset"],f["width"])==case["inputs"][ids[port]],(case,f)
    before=snapshot(new_artifact)
    action(project,session,digest,"existing_destination_refused","export-vectors",False,new_artifact)
    assert snapshot(new_artifact)==before
    # Even a different fresh path cannot replay the consumed export action.
    action(project,session,digest,"new_destination_replay_refused","export-vectors",False,work/"replayed-new-path")
    assert not (work/"replayed-new-path").exists()
    decision=json.loads((session/"decision-export.json").read_text())
    assert decision["consumed"] is True and decision["destination"]==str(new_artifact) and decision["review_sha256"]==digest
    # A copied prepared session is not the reviewed canonical session.
    # An attacker removing action ledgers cannot authorize new actions.
    clone=work/"cloned-prepared-session"
    shutil.copytree(session,clone,ignore=shutil.ignore_patterns("decision-*.json"))
    assert not (clone/"decision-export.json").exists()
    action(project,clone,digest,"copied_session_export_refused","export-vectors",False,work/"cloned-approval-export")
    action(project,clone,digest,"copied_session_apply_refused","apply-assertions",False)
    assert not (work/"cloned-approval-export").exists()

    # Actual rejected spec schema/semantic inputs. A pure-positive proposal
    # can be rejected at plan or prepare; it may never produce READY review.
    def invalid_spec(name,mutate,allow_plan=False):
        changed=copy.deepcopy(spec);mutate(changed);path=work/(name+".spec.json");put(path,changed)
        if allow_plan:
            # Negative trajectory copied from healthy is typed but must fail
            # a real checker, not be accepted based on declared result.
            ss,pp=plan(project,path,name)
            prepare(project,ss,pp["plan_sha256"],name,False)
            action(project,ss,pp["plan_sha256"],name+"-cannot-apply","apply-assertions",False)
        else:plan(project,path,name,False)
        assert snapshot(project)==baseline
    invalid_spec("raw-hdl-in-rule",lambda d:d["rules"][0].update(raw_sv="$system(\"xx\")"))
    invalid_spec("golden-from-dut",lambda d:d["arithmetic"].update(expected_source="dut"))
    invalid_spec("wrong-width",lambda d:d["arithmetic"]["operand_a"].update(width=7))
    invalid_spec("non-input",lambda d:d["arithmetic"]["operand_a"].update(port_id=ids["y"]))
    invalid_spec("weaken-existing-rule",lambda d:d["rules"].append({"kind":"CTRL_KNOWN","enabled":False}))
    invalid_spec("nonexistent-kind",lambda d:d["rules"][0].update(kind="MODEL_SUPPLIED_SV"))
    invalid_spec("pure-positive-no-negative",lambda d:d.update(trajectories=d["trajectories"][:1]))
    def wrong_negative(d):d["trajectories"][1]["samples"]=copy.deepcopy(d["trajectories"][0]["samples"])
    invalid_spec("typed_negative_did_not_trigger",wrong_negative,True)
    ss,pp=plan(project,spec_path,"unavailable_tool")
    prepare(project,ss,pp["plan_sha256"],"missing_local_eda",False,tools=False)

    # Every real stale-input failure leaves the *current* user's bytes
    # untouched. Restore only the test-owned mutation after checking refusal.
    def stale(path,mutate,label):
        original=path.read_bytes();st=path.stat()
        try:
            path.write_bytes(mutate(original));changed=snapshot(project)
            action(project,session,digest,label,"apply-assertions",False)
            assert snapshot(project)==changed,(label,"stale apply changed disk")
        finally:
            path.write_bytes(original);os.utime(path,ns=(st.st_atime_ns,st.st_mtime_ns))
    stale(spec_path,lambda b:b+b" ","changed_original_confirmed_spec")
    stale(module_dir/"pyslang"/"driver.pyi",lambda b:b+b"\n# changed module package fingerprint\n","changed_selected_parser_package")
    stale(rtl,lambda b:b+b"\n// late external edit\n","changed_external_source")
    stale(project/"tb/env/dut_rm.sv",lambda b:b+b"\n// late golden edit\n","changed_unrelated_golden")
    sva=project/"tb/sva/dut_sva.sv"
    stale(sva,lambda b:b.replace(b"module dut_sva",b"module bad_sva",1),"managed_outside_region_conflict")
    review_file=session/"draft.review.json";assert review_file.is_file()
    stale(review_file,lambda b:b.replace(b"READY_FOR_REVIEW",b"FORGED_READY",1)+b" ","changed_frozen_review_record")
    assert snapshot(project)==baseline

    action(project,session,"0"*64,"wrong_assertion_approval","apply-assertions",False)
    rm=project/"tb/env/dut_rm.sv";frozen_rm=sha(rm)
    original_source={k:((project/k).read_bytes(),(project/k).stat()) for k in
        ["svut.project.json",".ut-state.json","tb/sva/dut_sva.sv","tb/env/dut_pkg.sv","tb/tb_top.sv"]}
    action(project,session,digest,"explicit_apply_actual_i05","apply-assertions",True)
    changed=snapshot(project);diff_paths={k for k in changed.keys()|baseline.keys() if changed.get(k)!=baseline.get(k)}
    assert diff_paths and all(k in {"svut.project.json",".ut-state.json","tb/sva/dut_sva.sv",
                     "tb/env/dut_pkg.sv","tb/tb_top.sv"} or k.startswith(".ut-backup-")for k in diff_paths),diff_paths
    current=json.loads((project/"svut.project.json").read_text())
    assert current["dut"]["compile_identity"]!=ir["dut"]["compile_identity"]
    assert all(any(r.get("kind")==kind and r["enabled"]for r in current["assertions"])for kind in (*NEW_KINDS,"CTRL_KNOWN"))
    assert sha(rm)==frozen_rm and "M03 KEEP_ORIGINAL_USER_SVA" in sva.read_text()
    assert json.loads((session/"decision-apply.json").read_text())["consumed"] is True
    # Restore only the test-owned exact original managed bytes temporarily;
    # application is still consumed and may not replay.
    after_source={k:((project/k).read_bytes(),(project/k).stat()) for k in original_source}
    def restore(images):
        for k,(data,stat) in images.items():
            f=project/k;f.write_bytes(data);os.utime(f,ns=(stat.st_atime_ns,stat.st_mtime_ns))
    restore(original_source)
    try:action(project,session,digest,"apply_replay_after_exact_original_restored","apply-assertions",False)
    finally:restore(after_source)
    action(project,session,digest,"old_vector_after_assertion_change","export-vectors",False,work/"stale-layout-export")
    assert not (work/"stale-layout-export").exists()

    bad_project,_,bad_ir=create("actual_invalid_user_sva")
    bad_sva=bad_project/"tb/sva/dut_sva.sv"
    original=bad_sva.read_text()
    bad_sva.write_text(original.replace("// USER_CODE_BEGIN: assertions","// USER_CODE_BEGIN: assertions\n    property definitely_invalid_syntax !!!",1))
    old=bad_project.parent/"assertions.json"
    replacement=json.loads(command([cli,"project-ir","assertions",bad_project,old],"invalid-user-region-preview",True).stdout)
    command([cli,"project-ir","assertions",bad_project,old,"--accept",replacement["review_digest"]],"invalid-user-region-accept",True)
    bad_ir=json.loads((bad_project/"svut.project.json").read_text())
    bad_spec=work/"bad-syntax.spec.json";put(bad_spec,confirmed_spec(bad_ir))
    bad_session,bad_plan=plan(bad_project,bad_spec,"actual_invalid_user_sva")
    prepare(bad_project,bad_session,bad_plan["plan_sha256"],"isolated_parser_rejects_invalid_sva",False,env=polluted)
    assert not marker.exists() and not (bad_session/"draft.review.json").exists()
    assert any(x.stat().st_size>0 for x in bad_session.glob("local-check-*/syntax.log"))
    # Independent S09 shift representability and divzero/minint policies.
    # New isolated actual canonical fixtures; do not mutate first project.
    shift,_,shift_ir=create("narrow_shift",aw=8,bw=3)
    shift_spec=confirmed_spec(shift_ir,"shift_left_zero",aw=8,bw=3)
    shift_file=work/"narrow-shift.spec.json";put(shift_file,shift_spec)
    ss,pp=plan(shift,shift_file,"narrow_shift");review=prepare(shift,ss,pp["plan_sha256"],"narrow_shift")
    s={x["label"]:x for x in review["boundary_cases"]}
    assert s["shift_0"]["status"]==s["shift_W-1"]["status"]=="READY",s
    for name in ("shift_W","shift_W+1"):assert s[name]["status"]=="SKIPPED" and s[name]["reason"],s

    div,_,div_ir=create("signed_div",aw=8,bw=8,signed=True)
    div_spec=confirmed_spec(div_ir,"divide_signed",aw=8,bw=8,signed=True)
    bad=copy.deepcopy(div_spec);bad["arithmetic"]["divide_by_zero"]=None
    non=work/"divzero-policy-missing.spec.json";put(non,bad);plan(div,non,"missing_divzero_semantics",False)
    div_file=work/"signed-div.spec.json";put(div_file,div_spec);ss,pp=plan(div,div_file,"specified_div")
    review=prepare(div,ss,pp["plan_sha256"],"specified_div")
    ca={x["label"]:x for x in review["boundary_cases"]};res=div_spec["arithmetic"]["result"]["port_id"]
    assert ca["divide_by_zero"]["expected"][res]=="11111111" and ca["min_div_minus_one"]["expected"][res]=="10000000",ca
    if a.ui_fixture:
        # Separate untouched real canonical project for actual GUI approval
        # tests, not the project whose I05 assertion set was already changed.
        ui,_,u_ir=create("ui_fixture");ui_spec=work/"ui-fixture.spec.json"
        put(ui_spec,confirmed_spec(u_ir))
        descriptor={"schema":"svut.ai.draft.fixture.v1","project":str(ui),"spec":str(ui_spec),
                    "iverilog":str(iv),"vvp":str(vvp),"python":str(python),"pyslang_dir":str(module_dir),
                    "original_compile_identity":u_ir["dut"]["compile_identity"]}
        a.ui_fixture.parent.mkdir(parents=True,exist_ok=True)
        if a.ui_fixture.exists():
            old=json.loads(a.ui_fixture.read_text());old_project=Path(old.get("project","")).resolve()
            assert old.get("schema")==descriptor["schema"] and old_project.is_relative_to(a.evidence.resolve()) and old_project.parent.name=="ui_fixture"
        temp=a.ui_fixture.with_name(a.ui_fixture.name+".pending")
        assert not temp.exists();put(temp,descriptor);os.replace(temp,a.ui_fixture)
    print("M03 actual independent spec / boundary bundle / positive-negative F10 / reviewed I05 PASS",work,flush=True)

if __name__=="__main__":
    main()
