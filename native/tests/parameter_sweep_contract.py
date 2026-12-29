"""E07 real parameter matrix. No simulated compiler, runner, or DUT output.
Icarus procedural checks are explicitly L1 limited.  Production UVS route
uses the separate canonical S13/F08 path and cannot inherit L1 qualification.
"""
import hashlib
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import time

CLI, IV, VVP, IVL = map(lambda p: str(pathlib.Path(p).resolve()), sys.argv[1:5])
def call(*args, ok=True, timeout=90):
    p = subprocess.run(list(map(str, args)), text=True, capture_output=True, timeout=timeout)
    print("E07", *args, "rc", p.returncode, flush=True)
    assert p.returncode>=0 and (p.returncode == 0) == ok, (p.stdout[-8000:], p.stderr[-8000:])
    return json.loads(p.stdout) if p.stdout.startswith("{") else None

def matrix(*args, **kwargs): return call(CLI, "parameter-sweep", *args, **kwargs)
def put(path, obj): path.write_text(json.dumps(obj, indent=2) + "\n")
def sha(path): return hashlib.sha256(path.read_bytes()).hexdigest()
def inventory(root): return {str(p.relative_to(root)): sha(p) for p in root.rglob("*") if p.is_file()}

with tempfile.TemporaryDirectory(prefix="e07-matrix-中文-") as tmp:
    p = pathlib.Path(tmp)
    source, project = p / "sweep.sv", p / "base"
    source.write_text("""module sweep #(parameter W=8, DEPTH=2, PIPE=1, DELAY=0)
      (input logic clk, rst_n, wr, input logic [W-1:0] a,
       output logic [W-1:0] y, output logic [DEPTH-1:0] depth_mask);
      logic [W-1:0] q [0:DEPTH-1];
      always @(posedge clk or negedge rst_n)
        if(!rst_n) begin for(integer k=0;k<DEPTH;k=k+1) q[k]<=0; end
        else if(wr) begin q[0]<=a; for(integer k=1;k<DEPTH;k=k+1) q[k]<=q[k-1]; end
      assign y = PIPE==0 ? a : q[DEPTH-1];
      assign depth_mask = {DEPTH{1'b1}};
      if(DEPTH==3) begin : invalid_cfg
          e07_nonexistent_module fail_to_elaborate();
      end
      if(DELAY) begin : slow_cfg
          always @(posedge clk) repeat(DELAY) #0;
      end
    endmodule
    """)
    call(CLI, "project-ir", "create", source, project, "--clk", "clk", "--rst", "rst_n", "--rst_pol", "low")
    original = inventory(project)
    groups = [{"name":"byte", "values":{"W":"8","DEPTH":"2","PIPE":"1"}},
              {"name":"wide", "values":{"W":"33","DEPTH":"1","PIPE":"1"}},
              {"name":"bypass", "values":{"W":"33","DEPTH":"1","PIPE":"0"}},
              {"name":"compile_error", "values":{"W":"8","DEPTH":"3","PIPE":"1"}}]
    seeds = ["0001", "18446744073709551615"]
    def expected_rows(g, case):
        # Independent design specification of depth, hold and bypass. Do not
        # obtain any expectation by consuming the DUT or its generated TB.
        depth, pipe = int(g["values"]["DEPTH"]), int(g["values"]["PIPE"])
        q = ["zero"] * depth; result=[]
        stimulus = [(1,"zero",0),(0,"ones",1),(0,"seed_low",int(case=="fill")),
                    (0,"0x05",1),(0,"zero",0)]
        for reset, value, wr in stimulus:
            if reset: q = ["zero"] * depth
            elif wr: q = [value] + q[:-1]
            y = value if pipe==0 else q[-1]
            result.append({"reset":bool(reset),"drive":{"a":value,"wr":str(wr)},
                           "expect":{"y":{"value":y,"mask":"ones"},
                                     "depth_mask":{"value":"ones","mask":"ones"}}})
        return result
    cases=[]
    for testcase in ("fill","hold"):
        cases.append({"name":testcase, "variants":{g["name"]:expected_rows(g,testcase) for g in groups}})
    spec={"schema":"svut.parameter-sweep.v1","groups":groups,"cases":cases,"seeds":seeds,
          "bitfields":[{"target":"payload_t","port":"a","sv":"typedef struct packed { logic [W-1:0] payload; } payload_t;"}],
          "backend":{"kind":"icarus","compiler":IV,"runtime":VVP,"iverilog_base":IVL},
          "budget":{"jobs":2,"license_slots":1,"memory_mib":512,"memory_per_job_mib":256,
                    "disk_mib":32,"disk_per_task_mib":1,"timeout_seconds":60}}
    cfg=p/"spec.json"; put(cfg,spec)
    session=p/"session"; plan=matrix("plan",project,cfg,"--session",session)
    assert plan["status"]=="WAIT_APPROVAL" and len(plan["plan_sha256"])==64
    assert plan["forecast"]["total"]==16 and plan["forecast"]["selected"]==16
    assert plan["forecast"]["effective_jobs"]==1
    assert not (session/"groups").exists() and inventory(project)==original
    matrix("run",session,"--approve","0"*64,ok=False)
    assert not (session/"groups").exists()
    matrix("run",session,"--approve",plan["plan_sha256"],ok=False)
    status=matrix("status",session)
    assert status["summary"]["smoke_pass"]==12 and status["summary"]["compile_error"]==4,status
    assert status["summary"]["formal_pass"]==0
    assert len(status["matrix"])==4 and all(len(r["cells"])==2 for r in status["matrix"])
    successful=[t for t in status["tasks"] if t["state"]=="SMOKE_PASS"]
    assert len({t["task_id"] for t in successful})==12
    assert {t["seed"] for t in successful}=={"1","18446744073709551615"}
    for t in successful:
        a=session/t["attempt"]
        evidence=json.loads((a/"result.json").read_text())
        assert evidence["qualification"]=="L1" and evidence["formal_pass"] is False
        assert evidence["checked"]==10 and evidence["diff"]==0
        width=8 if t["group"]=="byte" else 33
        vectors=json.loads((a/"vectors.json").read_text())
        assert all(r["expect"]["y"]["width"]==width and len(r["expect"]["y"]["mask"])==width for r in vectors["rows"])
        assert json.loads((a/"bitfields.json").read_text())[0]["width"]==width
        assert plan["tasks"][[r["task_id"]for r in plan["tasks"]].index(t["task_id"])]["verification_obligations"]==10
        assert sha(a/"runtime.log")==evidence["runtime_sha256"]
        assert len(evidence["native_cache_key"])==64
    builds={g["name"]:g for g in status["groups"]}
    keys={g:builds[g]["native_cache_key"] for g in ("byte","wide","bypass")}
    assert len(set(keys.values()))==3
    assert all(builds[g]["cold_builds"]==1 and builds[g]["cache_hits"]>=3 for g in keys)
    docs={}
    for g in keys:
        root=session/builds[g]["project"]
        docs[g]=json.loads((root/"svut.project.json").read_text())
        assert len(docs[g]["project_id"])==32
        assert next(x for x in docs[g]["ports"] if x["name"]=="a")["width"]["bits"]==(8 if g=="byte" else 33)
        assert next(x for x in docs[g]["ports"] if x["name"]=="depth_mask")["width"]["bits"]==(2 if g=="byte" else 1)
    assert len({doc["project_id"] for doc in docs.values()})==3
    assert len({doc["dut"]["parameter_set_id"] for doc in docs.values()})==3
    assert inventory(project)==original
    before={t["task_id"]:sha(session/t["attempt"]/"result.json") for t in successful}
    matrix("resume",session,"--approve",plan["plan_sha256"],ok=False)
    after=matrix("status",session)
    assert {t["task_id"]:sha(session/t["attempt"]/"result.json") for t in after["tasks"] if t["state"]=="SMOKE_PASS"}==before

    # Cross-width input/expected/mask cannot be truncated or zero-extended
    # implicitly, even if an incorrect value could produce a benign match.
    spec["groups"]=groups[:3]
    spec["cases"]=[{"name":"wrong_width","variants":{"byte":[{"reset":True,"drive":{"a":"0x1ffffffff","wr":"0"},"expect":{"y":{"value":"0","mask":"ones"}}}],
            "wide":[{"reset":True,"drive":{"a":"0","wr":"0"},"expect":{"y":{"value":"0","mask":"ones","width":8}}}],
            "bypass":[{"reset":False,"drive":{"a":"0","wr":"0"},"expect":{"y":{"value":"1","mask":"ones"}}}]}}]
    spec["seeds"]=["1"]; put(cfg,spec)
    wrong=p/"wrong"; wf=matrix("plan",project,cfg,"--session",wrong)
    assert wf["forecast"]["preflight_invalid"]==2
    matrix("run",wrong,"--approve",wf["plan_sha256"],ok=False)
    ws=matrix("status",wrong)
    assert ws["summary"]["invalid"]==2 and ws["summary"]["fail"]==1
    assert all(t["state"]!="SMOKE_PASS" for t in ws["tasks"])

    # Filtered tasks never count as success; budget stop has separate state.
    spec["cases"]=[{"name":c["name"],"variants":{k:v for k,v in c["variants"].items() if k!="compile_error"}} for c in cases];spec["groups"]=groups[:3];spec["seeds"]=seeds
    spec["filter"]={"exclude":[{"group":"byte","case":"hold"}]}
    spec["budget"]["disk_mib"]=1;put(cfg,spec)
    blocked=p/"blocked"; bf=matrix("plan",project,cfg,"--session",blocked)
    assert bf["forecast"]["selected"]==10 and bf["forecast"]["filtered"]==2
    matrix("run",blocked,"--approve",bf["plan_sha256"],ok=False)
    bs=matrix("status",blocked)
    assert bs["summary"]["filtered"]==2 and bs["summary"]["budget_blocked"]>=1
    assert bs["summary"]["smoke_pass"]<bs["forecast"]["selected"]
    # A separately reviewed fresh plan must notice changed source bytes.
    spec["budget"]["disk_mib"]=32;put(cfg,spec)
    stale=p/"stale"; sf=matrix("plan",project,cfg,"--session",stale)
    raw=source.read_bytes();source.write_bytes(raw+b"\n// after approval\n")
    matrix("run",stale,"--approve",sf["plan_sha256"],ok=False)
    assert not(stale/"groups").exists();source.write_bytes(raw)
    # Real live cancel during a slow actual Icarus run. First complete task
    # must remain byte-for-byte preserved after resume, with no double count.
    slow={"name":"slow","values":{"W":"8","DEPTH":"1","PIPE":"0","DELAY":"100000"}}
    short=expected_rows(slow,"fill")
    long=short+[{"reset":False,"drive":{"a":"ones","wr":"1"},
                 "expect":{"y":{"value":"ones","mask":"ones"},"depth_mask":{"value":"ones","mask":"ones"}}}]*60
    spec["groups"]=[slow];spec["cases"]=[{"name":"short","variants":{"slow":short}},{"name":"long","variants":{"slow":long}}]
    spec["seeds"]=["1"];spec.pop("filter",None);put(cfg,spec)
    live=p/"live";lp=matrix("plan",project,cfg,"--session",live)
    child=subprocess.Popen([CLI,"parameter-sweep","run",str(live),"--approve",lp["plan_sha256"]],stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
    try:
        short_task,long_task=lp["tasks"];short_dir=live/"tasks"/short_task["task_id"]/"attempt-0000001"
        long_dir=live/"tasks"/long_task["task_id"]/"attempt-0000001"
        deadline=time.monotonic()+45
        while child.poll() is None and time.monotonic()<deadline:
            if (short_dir/"result.json").is_file() and (long_dir/"runtime.log").is_file() and not (long_dir/"result.json").exists():break
            time.sleep(.003)
        assert child.poll() is None and (long_dir/"runtime.log").exists(),"actual slow simulator never started"
        original_result=sha(short_dir/"result.json")
        matrix("cancel",live);child.wait(timeout=30);assert child.returncode!=0
        q=matrix("status",live)
        assert q["summary"]["smoke_pass"]==1 and q["summary"]["cancelled"]==1,q
        matrix("resume",live,"--approve",lp["plan_sha256"])
        q=matrix("status",live)
        assert q["summary"]["smoke_pass"]==2 and q["summary"]["formal_pass"]==0
        assert sha(short_dir/"result.json")==original_result and (long_dir.parent/"attempt-0000002"/"result.json").exists()
    finally:
        if child.poll() is None: child.kill();child.wait()
    # Two real concurrently running group workers under two license and two
    # memory reservations; masked-off actual high bit differences are not
    # counted, while selected low bits still match. No implicit truncation.
    groups_parallel=[{"name":"p8","values":{"W":"8","DEPTH":"1","PIPE":"0","DELAY":"100000"}},
                     {"name":"p33","values":{"W":"33","DEPTH":"1","PIPE":"0","DELAY":"100000"}}]
    mask_rows=[{"reset":False,"drive":{"a":"ones","wr":"0"},"expect":{"y":{"value":"0x0f","mask":"0x0f"}}}]*120
    spec["groups"]=groups_parallel;spec["cases"]=[{"name":"masked","variants":{"default":mask_rows}}]
    spec["budget"]["license_slots"]=2;spec["budget"]["jobs"]=2;put(cfg,spec)
    concurrent=p/"concurrent";cp=matrix("plan",project,cfg,"--session",concurrent)
    assert cp["forecast"]["effective_jobs"]==2 and cp["forecast"]["reserved_memory_mib"]==512
    matrix("run",concurrent,"--approve",cp["plan_sha256"])
    cs=matrix("status",concurrent);assert cs["summary"]["smoke_pass"]==2
    records=[]
    for t in cs["tasks"]:
        actual=concurrent/t["attempt"];r=json.loads((actual/"result.json").read_text());records.append(r)
        assert r["checked"]==120 and r["diff"]==0
        v=json.loads((actual/"vectors.json").read_text())["rows"][0]["expect"]["y"]
        assert v["mask"].count("1")==4 and v["width"] in (8,33)
        assert "[SVUT_E07_CHECK_V1]" in (actual/"runtime.log").read_text()
    assert max(int(r["physical_started_ns"])for r in records)<min(int(r["physical_ended_ns"])for r in records),records
    # Tamper a completed result's reviewed raw evidence; display must
    # downgrade it rather than silently rerun or duplicate successful work.
    first=concurrent/cs["tasks"][0]["attempt"];(first/"runtime.log").write_text("counterfeit receipt\n")
    matrix("resume",concurrent,"--approve",cp["plan_sha256"],ok=False)
    damaged=matrix("status",concurrent);assert damaged["summary"]["invalid"]==1 and damaged["summary"]["smoke_pass"]==1
    assert not (first.parent/"attempt-0000002").exists()
    print("E07 actual 3x2x2, group failure isolation, real W8/33 mask, two overlapping physical groups, budgets, live cancellation, resume and tamper guard",flush=True)
