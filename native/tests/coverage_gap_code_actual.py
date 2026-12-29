"""C03 code gap: actual C05 native missed line point -> reviewed static S13
candidate/companion -> actual native rerun bound to companion bytes. A
different real harness hitting the same line point cannot close this draft.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

DUT="""module gap_dut(input logic clk,rst_n,input logic [7:0] data_i,output logic hit_o);
    always_ff @(posedge clk) begin
        if(!rst_n) hit_o<=0;
        else if(data_i==8'd5) hit_o<=1;
        else hit_o<=0;
    end
endmodule
"""
BENCH="""module gap_code_tb;
    timeunit 1ns;timeprecision 1ps;
    logic clk=0,rst_n=0;logic[7:0] data_i=0;logic hit_o;
    gap_dut dut(.clk(clk),.rst_n(rst_n),.data_i(data_i),.hit_o(hit_o));
    always #5 clk=~clk;
    initial begin
        repeat(2) @(negedge clk);rst_n=1;data_i=8'd3;
        repeat(6) @(negedge clk);
        if(hit_o!==1'b0)$fatal(1,"baseline independently expects low");
        $finish;
    end
endmodule
"""
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def main():
    a=argparse.ArgumentParser(description=__doc__)
    a.add_argument("cli",type=Path);a.add_argument("verilator",type=Path);a.add_argument("coverage_tool",type=Path);a.add_argument("--evidence",type=Path,required=True)
    args=a.parse_args();cli=args.cli.resolve();verilator=args.verilator.resolve();tool=args.coverage_tool.resolve()
    args.evidence.mkdir(parents=True,exist_ok=True);work=Path(tempfile.mkdtemp(prefix="c03-code-",dir=args.evidence.resolve()))
    print("C03 code evidence",work,flush=True)
    def put(p,t):p.write_text(t,encoding="utf-8")
    def run(argv,label,ok=True,timeout=120):
        argv=list(map(str,argv));r=subprocess.run(argv,cwd=work,text=True,capture_output=True,timeout=timeout)
        put(work/(label+".log"),"COMMAND: "+repr(argv)+"\nEXIT:"+str(r.returncode)+"\n"+r.stdout+"\n"+r.stderr)
        assert (r.returncode==0)==ok,(label,r.returncode,r.stdout[-5000:],r.stderr[-10000:])
        return r
    rtl=work/"gap_dut.sv";put(rtl,DUT);project=work/"project";bench=work/"baseline.sv";put(bench,BENCH)
    doc=json.loads(run([cli,"project-ir","create",rtl,project,"--clk","clk","--rst","rst_n"],"canonical_project").stdout)
    source_id=doc["dut"]["source_id"]
    sources={p:sha(p)for p in (rtl,project/"svut.project.json",project/".ut-state.json",project/"tb/env/dut_scb.sv")}
    def capture(bench,label):
        session=work/label
        plan=json.loads(run([cli,"code-coverage","verilator-plan",project,bench,"--top","gap_code_tb","--verilator",verilator,
            "--coverage-tool",tool,"--session",session],label+"_plan").stdout)
        run([cli,"code-coverage","verilator-run",session,"--approve",plan["plan_sha256"]],label+"_run",timeout=360)
        snap=session/"snapshot.json"
        view=json.loads(run([cli,"code-coverage","inspect",project,snap],label+"_view").stdout)["snapshots"][0]
        assert view["native_evidence_state"]=="VERIFIED" and not view["formal_signoff"]
        return snap,view
    original,view=capture(bench,"baseline")
    orig=json.loads(original.read_text())
    baseline_sha=sha(original)
    # Actual uncovered line counter whose RTL source contains the confirmed
    # candidate input hypothesis. Never relabel the reported native metric.
    hits=[p for p in orig["points"]if p["metric"]=="line" and p["source_id"]==source_id and
          p["availability"]=="MEASURED" and int(p["count"])==0 and p["line"]==4]
    assert len(hits)==1,(hits,[(p["metric"],p["line"],p["count"],p["instance"])for p in orig["points"]if p["source_id"]==source_id])
    target=hits[0]
    hypo=work/"hypothesis.json";put(hypo,json.dumps(dict(schema="svut.coverage.gap.hypothesis.v1",
        pins={"data_i":"00000101"},hold_ticks=3,reason="reviewed input hypothesis for the actual missed line point")))
    opt=["--snapshot",original,"--source",source_id,"--instance",target["instance"],"--metric","line",
         "--point",target["point_id"],"--line",target["line"],"--seed","00051"]
    blocked=json.loads(run([cli,"coverage","gap","code-preview",project,*opt],"no_dut_reachability_guess").stdout)
    assert blocked["status"]=="BLOCKED" and not blocked["source"]
    d=json.loads(run([cli,"coverage","gap","code-preview",project,*opt,"--hypothesis",hypo],"reviewed_code_preview").stdout)
    assert d["status"]=="READY" and d["gap_state"]=="OPEN" and d["source_ref"]["kind"]=="code"
    assert d["source_ref"]["source_sha256"]==sources[rtl] and d["source_ref"]["instance"]==target["instance"]
    assert d["source_ref"]["point_id"]==target["point_id"] and d["source_ref"]["line"]==target["line"]
    assert d["source_ref"]["snapshot_sha256"]==orig["snapshot_sha256"] and d["seed"]=="00051"
    assert d["code_probe"] and len(d["code_probe_sha256"])==64 and d["diff"]
    assert not (work/"applied").exists()
    draft=work/"draft.json";put(draft,json.dumps(d))
    bundle=work/"applied";run([cli,"coverage","gap","apply",project,draft,"--accept",d["review_digest"],"--output",bundle],"explicit_apply")
    probe=bundle/"gap.code_probe.sv";assert sha(probe)==d["code_probe_sha256"]
    approval_file=bundle/"gap.applied.json";approval_bytes=approval_file.read_bytes()
    approval=json.loads(approval_bytes)
    assert approval["files"]["gap.code_probe.sv"]==sha(probe)
    try:
        approval_file.unlink()
        denied=work/"unapproved_companion"
        run([cli,"code-coverage","verilator-plan",project,probe,"--top","gap_code_tb","--verilator",verilator,
            "--coverage-tool",tool,"--session",denied],"missing_application_companion_refused",ok=False)
        assert not denied.exists()
    finally: approval_file.write_bytes(approval_bytes)
    def verify(snap,label,ok=True):
        j=json.loads(run([cli,"coverage","gap","verify",project,bundle,"--code-snapshot",snap],label,ok=ok).stdout)
        assert j["schema"]=="svut.coverage.gap.result.v1" and not j["formal_signoff"]
        return j
    wrong=verify(original,"old_run_cannot_close",False);assert wrong["status"]!="CLOSED"
    closed_snapshot,newview=capture(probe,"actual_companion")
    assert json.loads((closed_snapshot.parent/"plan.json").read_text())["coverage_gap_application"]==approval
    result=verify(closed_snapshot,"actual_code_gap_closes")
    assert result["application_sha256"]==approval["application_sha256"]
    try:
        approval_file.unlink()
        assert verify(closed_snapshot,"missing_applied_proof_refused",False)["status"]!="CLOSED"
    finally: approval_file.write_bytes(approval_bytes)
    assert result["status"]=="CLOSED" and int(result["actual_hits"])>=int(target["threshold"]),result
    assert result["source_ref"]["point_id"]==target["point_id"] and result["source_ref"]["instance"]==target["instance"]
    assert result["run_id"]!=orig["run_id"] and result["seed"]=="00051"
    # An unrelated real Verilator execution may hit exactly the same line point;
    # modifying the reviewed companion—even just source commentary—breaks
    # its approved identity. Never attribute its count to this gap draft.
    other=work/"other_harness.sv";put(other,"// not the exact reviewed companion\n"+probe.read_text())
    other_snapshot,other_view=capture(other,"unrelated_actual")
    phase=json.loads(other_snapshot.read_text())
    hit=next(p for p in phase["points"]if p["point_id"]==target["point_id"] and p["instance"]==target["instance"])
    assert int(hit["count"])>=int(hit["threshold"]),hit
    assert verify(other_snapshot,"unrelated_actual_cannot_close",False)["status"]!="CLOSED"
    assert sha(original)==baseline_sha and {p:sha(p)for p in sources}==sources
    print("C03 actual native line point uncovered→reviewed companion→actual hit; unrelated actual hit refused; original source unchanged",flush=True)
if __name__=="__main__":main()
