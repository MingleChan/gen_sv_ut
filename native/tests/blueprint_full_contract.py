"""U05 five Blueprints. Actual canonical generation, preview, L1 physical
independent oracle and mutation, formal source static L0, auxiliary receipts.
Never labels Icarus as formal signoff."""
import hashlib
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import time

CLI,ICARUS,VVP=(str(pathlib.Path(x).resolve())for x in sys.argv[1:4])
REPO=pathlib.Path(__file__).resolve().parents[2]
KINDS=("alu-pipeline","rv-fifo","csr-datapath","round-robin-arbiter","external-sram")
NEW=KINDS[2:]

def run(*argv,ok=True,cwd=None,timeout=120):
    args=list(map(str,argv));r=subprocess.run(args,cwd=cwd,capture_output=True,text=True,timeout=timeout)
    print(">",*args,"rc",r.returncode,flush=True)
    assert (r.returncode==0)==ok,(r.stdout[-8000:],r.stderr[-8000:])
    return r.stdout

def call(*argv,ok=True):
    text=run(CLI,"blueprint",*argv,ok=ok)
    return json.loads(text) if text.startswith("{")else None

def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()

def inventory(root):
    return {str(f.relative_to(root)):sha(f)for f in root.rglob("*")if f.is_file()}

catalog=call("list")
assert [item["id"]for item in catalog["blueprints"]]==list(KINDS),"U05 all five Blueprint entries required"
assert catalog["early_only"]is False and not catalog.get("remaining")
with tempfile.TemporaryDirectory(prefix="u05-full-中文 ")as td:
    base=pathlib.Path(td)
    event_ids=set()
    for name in NEW:
        variants={}
        for variant in ("normal","fault"):
            root=base/(name+" "+variant);start=time.monotonic()
            manifest=call("generate",name,root,"--variant",variant)
            assert manifest["id"]==name and manifest["variant"]==variant and not manifest["early_only"]
            project=root/manifest["project"]
            ir=json.loads((project/"svut.project.json").read_text())
            assert ir["schema"]=="svut.project.v1"
            if name=="csr-datapath":
                assert "control_plane"in ir["extensions"]
                assert ir["channels"][0]["mode"]=="ordered_untagged"
            if name=="external-sram":
                assert "p10_responders"in ir["extensions"]
                assert ir["channels"][0]["mode"]=="ordered_untagged"
            assert all((root/manifest[k]).is_file()for k in ("rtl","golden","obligations","assertions","handoff"))
            assert (root/manifest["scenario"]).is_dir()
            variants[variant]=sha(root/manifest["rtl"])
            original=inventory(root)
            view=call("preview",root)
            assert inventory(root)==original and view["formal_signoff"]is False
            assert view["canonical_ir"]==ir and view["generated_harness_sha256"]==sha(root/manifest["golden"])
            assert view["scenario"]["layout_sha256"] and view["scenario"]["rows"]>0
            assert all(r["count"]>0 for r in view["obligations"]["required"])
            run(sys.executable,"-B",REPO/"benchmarks/lint.py",cwd=project/"sim")
            # Standalone formal property companion really parses/elaborates;
            # this is distinct from the actual procedural L1 assertion run.
            top={"csr-datapath":"blueprint_csr_assertions","round-robin-arbiter":"blueprint_arbiter_assertions","external-sram":"blueprint_sram_assertions"}[name]
            from pyslang.driver import Driver
            former=pathlib.Path.cwd()
            try:
                os.chdir(root/"reference")
                d=Driver();d.addStandardArgs()
                assert d.parseCommandLine(f"slang --top {top} --timescale 1ns/1ps formal-assertions.sv")
                assert d.processOptions() and d.parseAllSources()
                assert d.runFullCompilation()
            finally:os.chdir(former)
            result=call("run",root,"--iverilog",ICARUS,"--vvp",VVP,ok=variant=="normal")
            backend=result["backend_result"]
            assert result["status"]==("smoke_pass"if variant=="normal"else"fault_reproduced"),result
            assert result["verification_pass"]==(variant=="normal") and not result["formal_signoff"]
            assert backend["actual_level"]=="L1" and backend["backend"]["verified_executable"] and backend["waveform_observed"]
            assert backend["generated_harness_sha256"]==view["generated_harness_sha256"] and backend["scenario"]==view["scenario"]
            assert not backend["judgment"]["formal_pass"]
            rows=backend["audit"]["obligations"]
            assert {r["field"]:r["required"]for r in rows}=={r["field"]:r["count"]for r in view["obligations"]["required"]},rows
            if variant=="normal":
                assert backend["judgment"]["smoke_pass"] and all(r["required"]==r["checked"]and not r["diff"]and not r["unknown"]for r in rows)
            else:
                assert backend["judgment"]["audit"]=="FAIL" and any(r["diff"]or r["unknown"]for r in rows)
            sources=[r["path"]for r in backend["compiled_sources"]]
            if name=="csr-datapath":
                assert any(p.endswith("/dut_csr_agent.sv")for p in sources)
                assert "[SVUT_P09_BEGIN_V1]"in backend["log"] and "[SVUT_P09_SUMMARY_V1]"in backend["log"]
            elif name=="external-sram":
                assert any(p.endswith("/svut_responders.sv")for p in sources)
                assert "[SVUT_P10_BEGIN_V1]"in backend["log"] and "[SVUT_P10_SUMMARY_V1]"in backend["log"]
            else:
                assert view["scenario"]["schema"]=="svut.scenario.layout.v1"
                assert "ARB_BLUEPRINT_TRACE"in backend["log"]
            if name!="round-robin-arbiter":
                identity=backend["event_identity"];key=(identity["run_id"],identity["task_id"])
                assert key not in event_ids;event_ids.add(key)
                events=[json.loads(row.split(" ",1)[1])for row in backend["log"].splitlines()if row.startswith("[SVUT_EVENT_V2] ")]
                assert {(e["run_id"],e["task_id"])for e in events}=={key}
                assert [e["event_seq"]for e in events]==list(range(1,len(events)+1))
                assert all(e["sample_region"]=="pre_nba_edge"for e in events)
                assert backend["audit"]["elastic"]["accepted"]==view["scenario"]["rows"]==backend["audit"]["elastic"]["completed"]
                assert backend["audit"]["event_evidence"]["complete"]
                aux=backend["audit"]["auxiliary_receipts"];assert len(aux)==1
                assert aux[0]["started"]==aux[0]["completed"]==(8 if name=="csr-datapath"else 10),aux
                assert not aux[0]["errors"]and not aux[0]["pending"]
            assert (root/result["report"]).is_file()and(root/result["run_handoff"]).is_file()
            current=inventory(root)
            assert all(current[name]==d for name,d in original.items()) and all(p.startswith("reports/")for p in current.keys()-original.keys())
            assert time.monotonic()-start<=180,"three-step first-run budget"
            print(name,variant,result["status"],"actual obligations",rows,flush=True)
        assert variants["normal"]!=variants["fault"]
        root=base/(name+" normal");manifest=json.loads((root/"blueprint.json").read_text())
        # Genuine second run of the same reviewed example never reuses its
        # original physical event run/task identity or evidence directory.
        last=1
        if name=="csr-datapath":
            again=call("run",root,"--iverilog",ICARUS,"--vvp",VVP)
            ids=again["backend_result"]["event_identity"];key=(ids["run_id"],ids["task_id"])
            assert key not in event_ids and again["report"].startswith("reports/run-2/")
            event_ids.add(key);last=2
        oracle=root/manifest["golden"];raw=oracle.read_bytes();oracle.write_bytes(raw+b"\n// counterfeit golden\n")
        # Forged manifest SHA cannot turn a replacement oracle into known one.
        manifest["files"][manifest["golden"]]=sha(oracle)
        (root/"blueprint.json").write_text(json.dumps(manifest))
        call("preview",root,ok=False)
        call("run",root,"--iverilog",ICARUS,"--vvp",VVP,ok=False)
        assert not (root/"reports"/("run-"+str(last+1))).exists()
        print(name,"independent oracle tampering blocked",flush=True)
    # Ordinary E04/S13 still reject auxiliary project ownership.
    aux=base/"csr-datapath fault"/"project"
    run(CLI,"backend","quick",aux,"--profile","alu","--iverilog",ICARUS,"--vvp",VVP,ok=False)
    src=base/"foreign.stim";src.write_text("active=1\n")
    run(CLI,"scenario",src,"--project",aux,"--seed","1","--preview",ok=False)
print("U05 five-catalog, actual normal/fault auxiliary and arbitration, static formal L0, negative provenance gates passed")
