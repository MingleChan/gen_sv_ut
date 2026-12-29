"""E04: actual executable/flag ceiling and generated-project Icarus quick run.
No full-class TB edit, fixture-only executable replacement, or synthetic PASS.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

CLI, ICARUS, VVP = map(lambda s: str(Path(s).resolve()), sys.argv[1:4])
ROOT = Path(__file__).resolve().parents[2]
STUDIO = str(Path(sys.argv[4]).resolve()) if len(sys.argv)>4 else None
KEYS = {"class", "virtual_interface", "mailbox", "clocking", "four_state", "sva", "coverage", "waveform", "exit_code"}

def run(argv, expected=True):
    p=subprocess.run(list(map(str,argv)),text=True,capture_output=True,timeout=65)
    assert (p.returncode == 0)==expected,(argv,p.returncode,p.stdout,p.stderr)
    return p

def declare(name,version,flags=(),ok=True,require=None):
    argv=[CLI,"backend","declare",name,"--version",version]
    for flag in flags: argv += ["--flag",flag]
    if require: argv += ["--require",require]
    d=json.loads(run(argv,ok).stdout)
    assert set(d["capabilities"])==KEYS,d
    assert all(x in {"supported","limited","unsupported","unverified"} for x in d["capabilities"].values()),d
    assert d["qualification"] != "FULL" and d["formal_signoff"] is False,d
    return d

known=declare("icarus","12.0",["-g2012","-grelative-include"])
assert known["level_ceiling"]=="L1"
assert known["capabilities"]["four_state"]=="supported"
assert known["capabilities"]["class"]=="unsupported" and known["capabilities"]["sva"] in {"limited","unsupported"}
for name in ("uvs","vcs","xcelium"):
    r=declare(name,"2026.12",[])
    assert r["level_ceiling"] is None and set(r["capabilities"].values())=={"unverified"},r
for ver,flags in (("12.1",["-g2012"]),("12.0",["-g2012","-gno-assertions"]),("12.0",[])):
    d=declare("icarus",ver,flags)
    assert d["level_ceiling"] is None and set(d["capabilities"].values())=={"unverified"},d
    declare("icarus",ver,flags,False,"L3")
verilator=declare("verilator","5.054",["--binary","--timing","--assert","-Wno-fatal","-CFLAGS","-std=c++20","-j","1"])
assert verilator["capabilities"]["four_state"]=="unsupported" and verilator["level_ceiling"]=="L1",verilator
assert verilator["capabilities"]["class"]=="unverified" and verilator["capabilities"]["sva"]=="unverified"
class_variant=declare("verilator","5.054",["--binary","-CFLAGS","-std=c++20","-Wno-fatal","-j","1"])
assert class_variant["capabilities"]["class"]=="limited" and class_variant["capabilities"]["sva"]=="unverified",class_variant
declare("verilator","5.054",["--binary","--timing","--assert","-Wno-fatal","-CFLAGS","-std=c++20","-j","1"],False,"L3")

matrix=json.loads(run([CLI,"backend","matrix"]).stdout)
assert matrix["schema"]=="svut.backend.matrix.v1" and matrix["reference_only"] is True and len(matrix["profiles"])==7
assert {x["name"] for x in matrix["profiles"]}=={"icarus","verilator","uvs","vcs","xcelium"}
for row in matrix["profiles"]:
    api=declare(row["name"],row["version"],row["flags"])
    assert {k:v for k,v in api.items() if k not in ("requested_level","request_eligible")}==row,(api,row)
    assert not row["verified_executable"]

def inventory(root):
    return {str(p.relative_to(root)):hashlib.sha256(p.read_bytes()).hexdigest() for p in root.rglob("*") if p.is_file()}

def project(root,stem,rtl,profile):
    src=root/(stem+".sv")
    src.write_text(rtl)
    dest=root/(stem+" project")
    argv=[CLI,"project-ir","create",src,dest,"-m","demo_alu" if profile=="alu" else "elastic_pipe",
          "--clk","clk","--edge","posedge","--rst","rst_n","--rst_pol","low"]
    if profile=="alu": argv += ["-P","W=13"]
    else:
        conf=root/"rv.json";conf.write_text(json.dumps(dict(mode="ordered_untagged",request_valid="req_valid",request_ready="req_ready",
            request_payload=["req_data"],response_valid="rsp_valid",response_ready="rsp_ready",response_payload=["rsp_data"],
            capacity=4,wait_ready=12,wait_available=20,wait_consume=12)))
        argv+=["--elastic",conf]
    d=json.loads(run(argv).stdout)
    assert d==json.loads((dest/"svut.project.json").read_text())
    return dest

ALU=(ROOT/"examples/demo_alu.sv").read_text()
# Actual ordered echo pipeline, single physical storage, arbitrary backpressure.
# No synthetic identities: the checker uses observed accepted payload/order.
RV="""module elastic_pipe(input logic clk,rst_n,req_valid,
 output logic req_ready,input logic [7:0] req_data,
 output logic rsp_valid,input logic rsp_ready,output logic [7:0] rsp_data);
 logic occupied; logic [7:0] saved;
 assign req_ready=!occupied||rsp_ready;
 assign rsp_valid=occupied; assign rsp_data=saved;
 always @(posedge clk or negedge rst_n) begin
   if(!rst_n) begin occupied<=0;saved<=0;end
   else begin
     if(rsp_ready) occupied<=0;
     if(req_valid&&req_ready) begin saved<=req_data;occupied<=1;end
   end
 end
endmodule
"""

def quick(dest,profile,*extra,ok=True,compiler=ICARUS,runtime=VVP):
    argv=[CLI,"backend","quick",dest,"--profile",profile,"--iverilog",compiler,"--vvp",runtime,*extra]
    before=inventory(dest)
    p=run(argv,ok)
    result=json.loads(p.stdout)
    assert inventory(dest)==before,"Quick run may not write/modify canonical sources or config"
    j=result["judgment"]
    assert not j["formal_pass"] and j["qualification"] in ("LIMITED","UNSUPPORTED"),result
    assert result["backend"]["formal_signoff"] is False
    return result

with tempfile.TemporaryDirectory(prefix="e04-中文 空格 ") as td:
    root=Path(td)
    results={}
    for profile,rtl in (("alu",ALU),("rv-echo",RV)):
        dest=project(root,profile,rtl,profile)
        pos=quick(dest,profile)
        assert pos["backend"]["level_ceiling"]=="L1" and pos["actual_level"]=="L1",pos
        assert pos["backend"]["verified_executable"] and pos["backend"]["capabilities"]["four_state"]=="supported"
        assert pos["judgment"]["smoke_pass"] and pos["judgment"]["status"]=="SMOKE_PASS",pos
        assert pos["audit"]["obligations"] and all(x["required"]>0 and x["checked"]==x["required"] for x in pos["audit"]["obligations"])
        # Even a detached raw log cannot be upqualified by explicit FULL.
        log=root/"quick.log";log.write_text(pos["log"])
        audit=json.loads(run([CLI,"audit",log,"--json","--qualification","FULL"]).stdout)
        assert audit["judgment"]==pos["judgment"],audit
        denied=quick(dest,profile,"--require","L3",ok=False)
        assert denied["judgment"]["execution"]=="NOT_STARTED" and denied["actual_level"] is None
        unknown=quick(dest,profile,"--flag","-gno-assertions",ok=False)
        assert unknown["judgment"]["execution"]=="NOT_STARTED" and unknown["backend"]["level_ceiling"] is None,unknown
        omitted=quick(dest,profile,"--fault","omit-check",ok=False)
        assert omitted["judgment"]["audit"] in ("FAIL","INCOMPLETE") and not omitted["judgment"]["smoke_pass"],omitted
        assert any(x["required"]>x["checked"] for x in omitted["audit"]["obligations"]),omitted
        flipped=(rtl.replace("result_o} <= value_q;","result_o} <= value_q ^ 1;") if profile=="alu" else rtl.replace("rsp_data=saved","rsp_data=saved ^ 8'h1"))
        assert flipped!=rtl
        bad=quick(project(root,profile+"-flip",flipped,profile),profile,ok=False)
        assert bad["judgment"]["audit"]=="FAIL" and any(x["diff"] for x in bad["audit"]["obligations"]),bad
        broken=(rtl.replace("valid_o <= valid_q;","valid_o <= 1'b0;") if profile=="alu" else rtl.replace("rsp_data=saved","rsp_data=saved ^ {7'b0,rsp_ready}"))
        assert broken!=rtl
        bad=quick(project(root,profile+"-protocol",broken,profile),profile,ok=False)
        assert bad["judgment"]["audit"]=="FAIL" and any(x["source"] in ("FLOW","OBS") for x in bad["judgment"]["failure_sources"]),bad
        results[profile]=pos
        if STUDIO:
            # Studio command-line parity is supplemental; a separate actual
            # mouse test drives its inline panel/QProcess before CI accepts.
            r=subprocess.run([STUDIO,"--backend-quick",profile,"--backend-iverilog",ICARUS,"--backend-vvp",VVP,str(dest)],
                text=True,capture_output=True,env={**os.environ,"QT_QPA_PLATFORM":"offscreen"},timeout=65)
            assert r.returncode==0,(r.stdout,r.stderr)
            shown=json.loads(r.stdout)
            assert shown==pos,(shown,pos)
    # Actual launched version probes, never an override pretending to be
    # Icarus12. A fake unknown compiler can only receive -V, not compile.
    if os.name!="nt":
        trace=root/"version-probe-trace";unknown=root/"iverilog-unregistered"
        import shlex
        unknown.write_text("#!/bin/sh\nprintf '%s\\n' \"$*\" >> "+shlex.quote(str(trace))+
            "\n[ \"$1\" = -V ] && { echo 'Icarus Verilog version 99.0 (stable) ()'; exit 0; }; exit 99\n")
        unknown.chmod(0o700)
        refused=quick(root/"alu project","alu",ok=False,compiler=unknown)
        assert trace.read_text().splitlines()==["-V"],trace.read_text()
        assert refused["backend"]["level_ceiling"] is None and refused["judgment"]["execution"]=="NOT_STARTED",refused
        assert refused["backend"]["compiler"]["version"]=="99.0"
    # E06's compile fingerprint doesn't include the resolved port-inventory
    # numeric width. A mismatched declaration may otherwise be silently padded
    # or truncated by Icarus. Require actual physical-port $bits proof.
    dest=project(root,"width",ALU,"alu")
    path=dest/"svut.project.json";doc=json.loads(path.read_text())
    for pin in doc["ports"]:
        if pin["name"] in ("data_a_i","data_b_i","result_o"):pin["width"]["bits"]=12
    path.write_text(json.dumps(doc))
    width=quick(dest,"alu",ok=False)
    assert width["actual_level"] is None and "[FLOW_ISSUE] KIND=PORT_WIDTH" in width["log"],width
    # Canonical source bytes and project digest cannot be silently drifted.
    dest=project(root,"drift",ALU,"alu")
    (root/"drift.sv").write_text(ALU+"\n// drift")
    drift=quick(dest,"alu",ok=False)
    assert drift["judgment"]["execution"]=="NOT_STARTED" and drift["actual_level"] is None,drift
print("E04 actual generated ALU/RV Icarus normal + fault/qualification/identity matrix passed")
