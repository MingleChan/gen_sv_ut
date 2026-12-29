"""Cross-adapter canonical ownership and project-bound receipt tests.
The generated DUT protocol simulation is tested by the separate P09/P10
physical tests; these synthetic audit rows test identity binding only.
"""
import copy,json,subprocess,sys,tempfile
from pathlib import Path
from csr_control_contract import dut_source,declaration,P08
cli=Path(sys.argv[1]).resolve()
def tool(args,ok=True):
    out=subprocess.run([str(cli),*map(str,args)],capture_output=True,text=True,timeout=90)
    assert (out.returncode==0)==ok,(args,out.returncode,out.stdout[-2000:],out.stderr[-2000:])
    return out
def write(path,obj):
    path.write_text(json.dumps(obj,indent=2)+"\n")
def main():
    with tempfile.TemporaryDirectory(prefix="w32-cross-") as tmp:
        d=Path(tmp);rtl=d/"dut.sv";text=dut_source("apb4")
        # Add a fresh independent endpoint to the real P09 DUT.
        at=text.index(");")
        text=text[:at]+", output logic out_valid, output logic [7:0] out_data, input logic out_ready"+text[at:]
        at=text.rfind("endmodule")
        rtl.write_text(text[:at]+"assign out_valid=req_valid; assign out_data=req_data;\n"+text[at:])
        csr=d/"csr.json";rsp=d/"rsp.json";ep=d/"ep.json"
        write(csr,declaration("apb4"));write(ep,P08)
        conf={"schema":"svut.responders.v1","responders":[{"name":"sink","kind":"sink","valid":"out_valid","ready":"out_ready","payload":["out_data"],"seed":"18446744073709551615","stall_ppm":0,"max_stall":0,"reset_rng":"restart","trace":True}]}
        write(rsp,conf)
        p=d/"project";cmd=["project-ir","create",rtl,p,"--elastic",ep,"--csr",csr,"--responders",rsp]
        doc=json.loads(tool(cmd).stdout)
        e=doc["extensions"];a=e["control_plane"]["id"];b=e["p10_responders"]["responders"][0]["id"]
        assert a.startswith("p09_") and b.startswith("p10_")
        roleids={*e["control_plane"]["ports"].values(),*e["p10_responders"]["responders"][0]["payload"],e["p10_responders"]["responders"][0]["ready"],e["p10_responders"]["responders"][0]["valid"]}
        assert not any(r.get("port_id") in roleids for r in doc["assertions"]+doc["coverage"])
        gen=d/"recreated";tool(["project-ir","generate",p/"svut.project.json",gen])
        assert json.loads((gen/"svut.project.json").read_text())["dut"]["compile_identity"]==doc["dut"]["compile_identity"]
        for path in ("tb/tb.f","tb/tb_top.sv","tb/env/dut_csr_agent.sv","tb/peripheral/svut_responders.sv"):
            assert (p/path).read_bytes()==(gen/path).read_bytes(),path
        bad=copy.deepcopy(conf);bad["responders"][0]={"name":"collision","kind":"req_ack","req":"pready","ack":"psel","mode":"level","latency":1,"timeout":2}
        write(rsp,bad);badroot=d/"collision";badcmd=cmd.copy();badcmd[3]=badroot
        tool(badcmd,False);assert not badroot.exists()
        # Tamper with the source inventory: validators must not accept absence.
        broken=copy.deepcopy(doc);broken["extensions"]["control_plane"].pop("source_id");badfile=d/"bad.json";write(badfile,broken);tool(["project-ir","validate",badfile],False)
        broken=copy.deepcopy(doc);broken["extensions"]["p10_responders"]["responders"][0].pop("source_id");write(badfile,broken);tool(["project-ir","validate",badfile],False)
        base=["[SVUT_FIELD_V1] CH=default FIELD=rsp_data REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0","[SVUT_FIELDS_END_V1] COUNT=1","[TB_TOP] SIMULATION PASS"]
        p09=[f"[SVUT_P09_BEGIN_V1] ID={a} KIND=APB4",f"[SVUT_P09_SUMMARY_V1] ID={a} KIND=APB4 TICKS=8 STARTED=1 COMPLETED=1 CANCELLED=0 PENDING=0 ERRORS=0 DATA=1"]
        p10=[f"[SVUT_P10_BEGIN_V1] ID={b} KIND=SINK",f"[SVUT_P10_SUMMARY_V1] ID={b} KIND=SINK TICKS=8 STARTED=1 COMPLETED=1 CANCELLED=0 PENDING=0 ERRORS=0"]
        log=d/"audit.log"
        for rows,ok in [(p09+p10,False),(p09,False),(p10,False),([],False),(p09+[x.replace(b,"p10_"+"f"*24) for x in p10],False)]:
            log.write_text("\n".join(rows+base)+"\n")
            out=tool(["audit",log,"--json","--project",p],ok)
            verdict=json.loads(out.stdout)
            assert verdict["judgment"]["formal_pass"]==ok and verdict["verdict"]==("COMPLETE" if ok else "INVALID"),verdict
        print("canonical mixed adapters, regenerated source identity, shared role conflict and rejection of missing physical evidence: PASS")
        if len(sys.argv)>2:
            write(rsp,conf)
            gui=d/"gui-project"
            subprocess.run([sys.argv[2],str(rtl),str(csr),str(rsp),str(gui),sys.argv[3]],check=True,timeout=45)
            result=json.loads((gui/"svut.project.json").read_text())
            assert result["extensions"]["control_plane"]["protocol"]=="apb4"
            assert result["extensions"]["p10_responders"]["responders"][0]["seed"]=="18446744073709551615"
            print("actual full Studio creation with both adapters: PASS")
if __name__=="__main__":main()
