"""W2.4 EARLY U05 only: real Icarus and production Blueprint three-step route.
No fixture simulator, no manual project edits for normal or fault. L1 only.
"""
import hashlib, json, os, pathlib, subprocess, sys, tempfile, time
CLI, ICARUS, VVP = (str(pathlib.Path(x).resolve()) for x in sys.argv[1:4])
def call(*argv, expected=0):
    p=subprocess.run([CLI,"blueprint",*map(str,argv)],capture_output=True,text=True,timeout=110)
    assert (p.returncode==0)==(expected==0),(argv,p.returncode,p.stdout,p.stderr)
    return json.loads(p.stdout) if p.stdout.startswith("{") else None
def sha(path): return hashlib.sha256(path.read_bytes()).hexdigest()
def inventory(root):
    return {str(p.relative_to(root)):sha(p) for p in root.rglob("*") if p.is_file()}
c=call("list")
assert c["schema"]=="svut.blueprint.catalog.v1" and c["early_only"] is False
assert [x["id"] for x in c["blueprints"]][:2]==["alu-pipeline","rv-fifo"]
with tempfile.TemporaryDirectory(prefix="u05-中文 空格 ") as temp:
    base=pathlib.Path(temp)
    for name in ("alu-pipeline","rv-fifo"):
        sources={}
        for variant in ("normal","fault"):
            start=time.monotonic();root=base/(name+" "+variant)
            manifest=call("generate",name,root,"--variant",variant)
            assert manifest["schema"]=="svut.blueprint.v1" and manifest["variant"]==variant
            project=root/manifest["project"]
            dut=json.loads((project/"svut.project.json").read_text())
            layout=json.loads((root/manifest["scenario"]/"scenario.layout.json").read_text())
            assert dut["schema"]=="svut.project.v1" and layout["schema"]=="svut.scenario.layout.v1"
            assert (root/manifest["rtl"]).is_file() and (root/manifest["golden"]).is_file()
            assert (root/manifest["obligations"]).is_file() and (root/manifest["handoff"]).is_file()
            assert "SMOKE" in (root/manifest["handoff"]).read_text() or "L1" in (root/manifest["handoff"]).read_text()
            assert layout["memh_sha256"]==sha(root/manifest["scenario"]/"scenario.memh")
            sources[variant]=sha(root/manifest["rtl"])
            original=inventory(root)
            # Second actual step read-only, re-verifies canonical IR + the
            # exact decoded scenario and independent generated golden bench.
            view=call("preview",root)
            assert inventory(root)==original and view["scenario"]["layout_sha256"]==layout["layout_sha256"]
            assert view["generated_harness_sha256"]==sha(root/manifest["golden"])
            assert view["scenario"]["rows"]==layout["total_cycles"]
            assert view["qualification"]=="L1" and view["formal_signoff"] is False
            result=call("run",root,"--iverilog",ICARUS,"--vvp",VVP,expected=0 if variant=="normal" else 1)
            backend=result["backend_result"];j=backend["judgment"]
            assert result["schema"]=="svut.blueprint.run.v1" and result["formal_signoff"] is False
            assert result["status"]==("smoke_pass" if variant=="normal" else "fault_reproduced")
            assert j["smoke_pass"]==(variant=="normal") and j["formal_pass"] is False
            assert backend["actual_level"]=="L1" and backend["backend"]["verified_executable"]
            assert backend["scenario"]["layout_sha256"]==layout["layout_sha256"]
            assert backend["scenario"]["rows"]==layout["total_cycles"]
            assert backend["generated_harness_sha256"]==view["generated_harness_sha256"]
            assert backend["waveform_observed"] and backend["audit"]["obligations"]
            assert all(x["required"]==12 for x in backend["audit"]["obligations"])
            if variant=="normal":
                assert all(x["required"]==x["checked"] and not x["diff"] for x in backend["audit"]["obligations"])
            else:
                assert j["audit"]=="FAIL" and any(x["diff"] or x["unknown"] for x in backend["audit"]["obligations"])
            if name=="rv-fifo":
                assert dut["channels"][0]["protocol"]["capacity"]==3
                assert "RV_BLUEPRINT_TRACE" in backend["log"] and "blocked=" in backend["log"] and "simultaneous=" in backend["log"]
                if variant=="normal":
                    assert "blocked=1" in backend["log"] and "simultaneous=9" in backend["log"]
            else:
                assert "ALU_BLUEPRINT_TRACE" in backend["log"] and "accepted=12" in backend["log"]
            assert (root/result["report"]).is_file() and json.loads((root/result["report"]).read_text())["backend_result"]==backend
            assert (root/result["run_handoff"]).is_file()
            # All originals survived, reports are additive and not project files.
            current=inventory(root);assert all(current[k]==v for k,v in original.items())
            assert all(k.startswith("reports/") for k in current.keys()-original.keys())
            assert time.monotonic()-start<=180,"early Blueprint 3-minute first-run gate exceeded"
            print(name,variant,result["status"],"rows",layout["total_cycles"],"elapsed",round(time.monotonic()-start,3))
        assert sources["normal"]!=sources["fault"],"fault must be real RTL mutation"
    root=base/"alu-pipeline normal"
    # Existing destination is never overwritten and tampered vectors block.
    old=inventory(root);call("generate","rv-fifo",root,expected=1);assert inventory(root)==old
    manifest=json.loads((root/"blueprint.json").read_text())
    vectors=root/manifest["scenario"]/"scenario.memh";before=vectors.read_bytes()
    vectors.write_bytes(before[:-1]+b"0")
    call("preview",root,expected=1);call("run",root,"--iverilog",ICARUS,"--vvp",VVP,expected=1)
    assert not any(p.name.startswith("run-2") for p in (root/"reports").iterdir())
    print("early Blueprint no-overwrite and actual scenario tamper negative PASS")
