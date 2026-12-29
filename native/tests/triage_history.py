"""D08: real native regression task proofs -> production history triage CLI."""
import copy
import hashlib
import json
import os
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile

CLI=Path(sys.argv[1]).resolve()
def sha(data): return hashlib.sha256(data).hexdigest()
def invoke(*args,cwd,env=None,rc=None):
    p=subprocess.run([str(CLI),*map(str,args)],cwd=cwd,env=env,text=True,capture_output=True,timeout=60)
    if rc is not None: assert p.returncode==rc,(args,p.returncode,p.stdout[-1000:],p.stderr[-1000:])
    return p
def record(root,run,pairs):
    location=root/"sim/log"/("run-"+run)
    bound=json.loads((location/"triage_run.json").read_text())
    context=bound["context"]
    assert bound["run_id"]==run and context["project"]==sha(root.resolve().as_posix().encode())
    manifest=dict(version=2,kind="regression",target="regress",runId=run,
        projectKey=context["project"],logSubdirectory=location.name,
        transactions=context["transactions"],sourceRevision=context["revision"],sourceFingerprint=context["build_inputs"],
        sourceMake=context["rules_and_make"],sourceOptions=context["model_and_options"],sourceProfile=context["profile"],
        sourceProblem="",collected=True,total=len(pairs),
        pairs=[],logFingerprints={})
    for case,seed in pairs:
        tag=case+"_"+seed
        log=location/f"sim_{tag}.log"
        proof=json.loads((location/f"judgment_{tag}.json").read_text())
        assert proof["run_manifest_sha256"]==sha((location/"triage_run.json").read_bytes())
        outcome=proof["original_result"]
        manifest["logFingerprints"][location.name+"/"+log.name]=sha(log.read_bytes())
        manifest["pairs"].append(dict(testcase=case,seed=seed,status=outcome["status"],judgment=outcome))
    path=root/(run+".json");path.write_text(json.dumps(manifest));return path,manifest

with tempfile.TemporaryDirectory(prefix="d08-native-") as tmp:
    root=Path(tmp)/"project"
    rtl=Path(__file__).resolve().parents[2]/"examples/increment.sv"
    invoke("-f",rtl,"-o",root,cwd=Path(tmp),rc=0)
    sim=root/"sim"
    uvs=sim/"uvs"
    uvs.write_text("#!/bin/sh\nexit 0\n");uvs.chmod(0o755)
    fake=sim/"make-fixture"
    fake.write_text("#!"+sys.executable+"\n"+'''import json,sys,os
from pathlib import Path
a=dict(x.split("=",1) for x in sys.argv[1:] if "=" in x)
tc,seed=a["TC"],a["SEED"];tag=tc+"_"+seed
r,t=a["E03_RUN_ID"],tag
scene=os.environ["D08_SCENE"]
bad=scene=="old" or (scene=="new" and tc=="tc_b") or scene=="wrong"
if scene=="wrong":r="foreign-run"
if scene=="smoke":
    Path(a["LOG_DIR"],"sim_"+tag+".log").write_text("[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1\\n"
      "[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=1 CYCLE=1 FIELD=carry_o EXP=1 ACT=0\\n"
      "[SVUT_OBLIGATION_V1] CH=ADD BEAT=0 FIELD=carry_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=1 UNREACHED=0 WAIVED=0 MASK=1 REASON=-\\n"
      "[SVUT_OBLIGATIONS_END_V1] COUNT=1\\n[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1\\n[TB_TOP] SIMULATION FAIL\\n")
    sys.exit(0)
beat=1 if seed in ("0007","7") else 2
event=dict(schema="svut.event.v2",run_id=r,task_id=t,event_seq=1,domain="clk",epoch=0,
    tick=100,sim_time_fs="100000",sample_region="clocking_1step",channel="ADD",input_seq=1,beat=beat,
    event="COMPARE",field="carry_o",width=1,expected="1",actual="0" if bad else "1",
    compare_mask="1",result="DIFF" if bad else "MATCH")
field="[SVUT_FIELD_V1] CH=ADD FIELD=carry_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF="+("1" if bad else "0")
if scene=="zero":
    Path(a["LOG_DIR"],"sim_"+tag+".log").write_text("[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=1 CYCLE=1 FIELD=carry_o EXP=1 ACT=0\\n[TB_TOP] SIMULATION FAIL\\n")
    sys.exit(0)
Path(a["LOG_DIR"],"sim_"+tag+".log").write_text("[SVUT_EVENTS_BEGIN_V2]\\n[SVUT_EVENT_V2] "+
 json.dumps(event,separators=(",",":"))+"\\n[SVUT_EVENTS_END_V2] COUNT=1\\n"+field+
 "\\n[SVUT_FIELDS_END_V1] COUNT=1\\n[TB_TOP] SIMULATION "+("FAIL" if bad else "PASS")+"\\n")
''');fake.chmod(0o755)
    def produce(run,cases,seeds,scene,smoke=False):
        pairs=[(c,s) for c in cases for s in seeds]
        location="log/run-"+run
        env={**os.environ,"SVUT_EVENT_RUN":run,"SVUT_RUN_EVENTS":run,"D08_SCENE":scene,
             "SVUT_QUALIFICATION":"FULL","SVUT_SMOKE":"1" if smoke else "0","SVUT_STALE_REASON":"",
             "PATH":str(sim)+os.pathsep+os.environ["PATH"],"MODE":"normal"}
        env.pop("SVUT_TRIAGE_CONTEXT",None)
        invoke("uvs","regress",fake,location,"unit","4"," ".join(cases)," ".join(seeds),"0","0","17","NEVER",
               cwd=sim,env=env,rc=1)
        return record(root,run,pairs)
    old,old_manifest=produce("11111111-1111-4111-8111-111111111111",["tc_a","tc_b"],["0007","7","9"],"old")
    new,new_manifest=produce("22222222-2222-4222-8222-222222222222",["tc_a","tc_b"],["0007","7"],"new")
    def triage(path,prior=None,rc=1):
        opt=["--baseline",prior] if prior else []
        return json.loads(invoke("triage","--history",root,path,*opt,cwd=sim,rc=rc).stdout)
    first=triage(old)
    assert first["context_verified"] and first["tasks"]==6 and len(first["groups"])==2,first
    assert sorted(len(g["members"]) for g in first["groups"])==[2,4],first
    assert all(x["qualification"]=="LIMITED" for g in first["groups"] for x in g["members"]),first
    assert {g["timing"] for g in first["groups"]}=={"beat:1/domain:clk","beat:2/domain:clk"}
    assert {x["seed"] for g in first["groups"] for x in g["members"]}=={"0007","7","9"}
    assert all(x["retryable"] and x["parent_run"]==old_manifest["runId"] and x["transactions"]=="17"
               for g in first["groups"] for x in g["members"])
    diff=triage(new,old)
    states={(r["case"],r["seed"]):r["state"] for r in diff["changes"]}
    assert states=={("tc_a","0007"):"unverified",("tc_a","7"):"unverified",("tc_b","0007"):"persistent",
                    ("tc_b","7"):"persistent",("tc_a","9"):"not_run",("tc_b","9"):"not_run"},states
    # A replaced success log is not a repair, even if it still says PASS.
    log=sim/"log"/new_manifest["logSubdirectory"]/"sim_tc_a_0007.log"
    backup=log.read_bytes();log.write_bytes(backup+b"\n")
    diff=triage(new,old)
    assert any(x["case"]=="tc_a" and x["seed"]=="0007" and x["state"]=="unverified" for x in diff["changes"])
    assert not any(x["case"]=="tc_a" and x["seed"]=="0007" and x["state"]=="resolved" for x in diff["changes"])
    log.unlink();log.symlink_to(sim/"log"/new_manifest["logSubdirectory"]/"sim_tc_a_7.log")
    assert any(not x["retryable"] and x["seed"]=="0007" for g in triage(new)["groups"] for x in g["members"])
    log.unlink();log.write_bytes(backup)
    sidecar=sim/"log"/new_manifest["logSubdirectory"]/"judgment_tc_a_0007.json"
    original_proof=sidecar.read_bytes()
    stripped=json.loads(original_proof);stripped.pop("expected_event_run")
    sidecar.write_text(json.dumps(stripped))
    data=triage(new,old)
    assert any(x["case"]=="tc_a" and x["seed"]=="0007" and x["state"]=="unverified" for x in data["changes"])
    sidecar.write_bytes(original_proof)
    # History metadata is a projection of the independent native run binding.
    saved_context=copy.deepcopy(new_manifest)
    for key,value in (("sourceRevision","f"*64),("sourceFingerprint","a"*64),
                      ("sourceOptions","b"*64),("sourceMake","c"*64),("transactions","18"),
                      ("sourceProfile","coverage/0/0")):
        new_manifest=copy.deepcopy(saved_context);new_manifest[key]=value;new.write_text(json.dumps(new_manifest))
        shifted=triage(new,old)
        assert not shifted["context_verified"] and shifted["baseline"]=="incompatible",shifted
    new_manifest=copy.deepcopy(saved_context)
    new_manifest["pairs"].append(new_manifest["pairs"][0]);new_manifest["total"]+=1;new.write_text(json.dumps(new_manifest))
    p=invoke("triage","--history",root,new,cwd=sim);assert p.returncode and not p.stdout
    new.write_text(json.dumps(saved_context))
    smoke,_=produce("44444444-4444-4444-8444-444444444444",["tc_a"],["0007"],"smoke",True)
    no_repair=triage(new,smoke)
    assert all(x["state"]!="resolved" for x in no_repair["changes"])
    assert all(not x["retryable"] for g in triage(smoke)["groups"] for x in g["members"])
    zero,_=produce("55555555-5555-4555-8555-555555555555",["tc_a"],["0007"],"zero")
    z=triage(zero)
    assert all(not x["retryable"] and x["evidence"]=="UNVERIFIED" for g in z["groups"] for x in g["members"]),z
    wrong,_=produce("33333333-3333-4333-8333-333333333333",["tc_a"],["0007"],"wrong")
    data=triage(wrong)
    assert data["groups"][0]["members"][0]["evidence"]=="UNVERIFIED" and not data["groups"][0]["members"][0]["retryable"]
    # Use the installed real GNU make and actual stock recipe, with only
    # the simulator/tool as a fixture. Normal recursive GNU make is eligible,
    # even when it exports space-escaped lists in MAKEFLAGS.
    real_make=shutil.which("make")
    assert real_make
    make_version=subprocess.run([real_make,"--version"],text=True,capture_output=True,check=True).stdout.splitlines()[0]
    print("D08 actual recursive build tool:",make_version,flush=True)
    template=sim/"test-sim-fixture"
    template.write_text("""#!/bin/sh
set -eu
printf '%s\\n' "$0" >> actual-recipe-trace
mkdir -p "$LOG_DIR"
printf '%s\\n' '[SVUT_FIELD_V1] CH=ADD FIELD=carry_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0' \\
 '[SVUT_FIELDS_END_V1] COUNT=1' '[TB_TOP] SIMULATION PASS' > "$LOG_DIR/sim_${TC}_${SEED}.log"
""")
    template.chmod(0o755)
    alternate=sim/"alternate_sim"
    shutil.copy2(template,alternate)
    uvs.write_text("""#!/bin/sh
set -eu
printf '%s\\n' compile >> actual-compiles
cp test-sim-fixture uvsim
chmod +x uvsim
""")
    uvs.chmod(0o755)
    base_env={**os.environ,"PATH":str(sim)+os.pathsep+os.environ["PATH"],"SVUT":str(CLI),
              "SVUT_QUALIFICATION":"FULL","SVUT_SMOKE":"0","SVUT_STALE_REASON":"","MODE":"normal"}
    for k in ("MAKEFLAGS","MFLAGS","GNUMAKEFLAGS","MAKEOVERRIDES","MAKEFILES","SKIP_COMP","SVUT_TRIAGE_CONTEXT"):
        base_env.pop(k,None)
    def uuid(n): return f"{n:08x}-0000-4000-8000-000000000000"
    def real_env(run,**overrides):
        return {**base_env,"SVUT_EVENT_RUN":run,"SVUT_RUN_EVENTS":run,**overrides}
    def actual_make(run,*,no_print=True,**more):
        loc="log/run-"+run
        cmd=[real_make]+(["--no-print-directory"] if no_print else [])+["regress","MODE=normal","TXN_NUM=17",
             "REGRESS_TCS=tc_sanity","REGRESS_SEEDS=0007 9","REGRESS_WAVE=0","REGRESS_COV=0","REGRESS_JOBS=2",
             "LOG_DIR="+loc,"WAVE_DIR=wave/run-"+run]
        launch=more.pop("launch",None)
        if launch is not None:
            cmd.append("SKIP_COMP=1");more["SVUT_TRIAGE_CONTEXT"]=json.dumps(launch,separators=(",",":"))
        result=subprocess.run(cmd,cwd=sim,env=real_env(run,**more),text=True,capture_output=True,timeout=60)
        assert result.returncode!=0,(cmd,result.stdout[-1500:],result.stderr[-1500:])
        return record(root,run,[("tc_sanity","0007"),("tc_sanity","9")])
    positive,positive_manifest=actual_make(uuid(10))
    assert triage(positive)["context_verified"]
    assert all(x["evidence"]=="UNVERIFIED" and not x["retryable"] for group in triage(positive)["groups"] for x in group["members"])
    actual_context=json.loads((sim/"log"/positive_manifest["logSubdirectory"]/"triage_run.json").read_text())["context"]
    assert (sim/"actual-compiles").read_text().splitlines()==["compile"]
    warm_context={k:v for k,v in actual_context.items() if k!="effective_options"}
    warm_context["run_id"]=uuid(11)
    warm,_=actual_make(uuid(11),launch=warm_context)
    assert triage(warm,positive)["context_verified"] and (sim/"actual-compiles").read_text().splitlines()==["compile"]
    # Real bare make is a supported EL7 command too. In GNU Make 3.82
    # its canonical recursive MAKEFLAGS has no "--" delimiter; with
    # --no-print-directory MFLAGS has a leading standalone "-".
    bare,bare_manifest=actual_make(uuid(12),no_print=False)
    assert triage(bare,positive)["context_verified"]
    assert bare_manifest["transactions"]=="17" and (sim/"actual-compiles").read_text().splitlines()==["compile"]

    # Alternate rules and environment make overrides really change the worker
    # recipe (as shown by the executable trace) but must not change its E01
    # result or issue a D08-verified manifest.
    def unbound(n,expected_recipe=None,**env):
        run=uuid(n);loc="log/run-"+run
        invoke("uvs","regress",real_make,loc,"increment","1","tc_sanity","0007","0","0","17","NEVER_MATCH",
               cwd=sim,env=real_env(run,**env),rc=1)
        folder=sim/loc
        assert not (folder/"triage_run.json").exists(),(n,env)
        proof=json.loads((folder/"judgment_tc_sanity_0007.json").read_text())
        assert not proof["original_result"]["formal_pass"] and proof["original_result"]["status"]=="UNCHECKED" and "run_manifest_sha256" not in proof,proof
        if expected_recipe:
            assert (sim/"actual-recipe-trace").read_text().splitlines()[-1].endswith(expected_recipe)
        forged=copy.deepcopy(positive_manifest)
        forged.update(runId=run,logSubdirectory="run-"+run,total=1,
                      pairs=[dict(testcase="tc_sanity",seed="0007",status="UNCHECKED",judgment=proof["original_result"])],
                      logFingerprints={"run-"+run+"/sim_tc_sanity_0007.log":sha((folder/"sim_tc_sanity_0007.log").read_bytes())})
        output=root/(run+".json");output.write_text(json.dumps(forged))
        guarded=triage(output,positive)
        assert not guarded["context_verified"] and guarded["baseline"]=="incompatible",guarded
    for i,name in enumerate(("GNUmakefile","makefile"),20):
        alternate_make=sim/name
        alternate_make.write_text("sim:\n\t@./alternate_sim\n")
        try: unbound(i,expected_recipe="alternate_sim")
        finally: alternate_make.unlink()
    injection=sim/"external.mk"
    injection.write_text("override SIM_EXEC := ./alternate_sim\n")
    unbound(22,expected_recipe="alternate_sim",MAKEFILES=str(injection))
    unbound(23,expected_recipe="alternate_sim",MAKEFLAGS="-- SIM_EXEC=./alternate_sim")
    unbound(24,expected_recipe="uvsim",SKIP_COMP="1")
    unbound(26,expected_recipe="uvsim",MAKEOVERRIDES="SIM_EXEC=./alternate_sim")
    # A legacy formatting sentinel/assignment spelling never relaxes the
    # strict whitelist of flags, variables, or their exported values.
    unbound(27,MAKEFLAGS="SIM_EXEC=./alternate_sim",MFLAGS="",MAKELEVEL="1",
            MAKEOVERRIDES="${-*-command-variables-*-}")
    unbound(28,MAKEFLAGS="MODE=normal",MFLAGS="- --no-print-directory -r",MAKELEVEL="1",
            MAKEOVERRIDES="${-*-command-variables-*-}")
    # Even a plausible Studio recursion marker cannot certify a stale or
    # missing compile cache. Keep the normal E01 result, not a trusted binding.
    stamp=sim/".uvs-key";saved_stamp=stamp.read_bytes()
    stamp.write_text("0"*64)
    unsafe_context={**warm_context,"run_id":uuid(25)}
    try:
        unbound(25,expected_recipe="uvsim",SKIP_COMP="1",MAKEFLAGS="-- SKIP_COMP=1",
                SVUT_TRIAGE_CONTEXT=json.dumps(unsafe_context,separators=(",",":")))
    finally:
        stamp.write_bytes(saved_stamp)
    print("D08 actual native tasks: validated E01/E03 and run manifest, raw seed identity/beat grouping, not_run, stale/symlink/duplicate/foreign identity fail closed; canonical GNU make cold/warm eligible, three actual recipe overrides and external skip unverified")
