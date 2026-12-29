"""Native P08 project contract and formal generated TB (not the frozen FLOW fixture)."""
import argparse
import copy
import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile
import sys

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]

# Two physical DUTs: an untagged configurable elastic pipeline and a tagged
# FIFO with explicit flush / per-tag kill. Both share an actual four-entry
# ordered buffer. No response tag is invented for the ordinary pipeline.
def rtl(tagged):
    tags=("""
  input logic [63:0] req_epoch,req_seq,
  output logic [63:0] rsp_epoch,rsp_seq,
  input logic flush,kill,
  input logic [63:0] kill_epoch, kill_seq,
""" if tagged else "")
    outputs=("""
    rsp_epoch = n!=0 ? epochs[0] : 0;
    rsp_seq = n!=0 ? seqs[0] : 0;
    if (tag_gap) rsp_seq=rsp_seq+1;
    if (tag_replay && rsp_seq!=0) rsp_seq=rsp_seq-1;
    if (tag_stale) rsp_epoch=rsp_epoch-1;
    if (flush || (kill && n!=0 && epochs[0]==kill_epoch && seqs[0]==kill_seq)) rsp_valid=0;
""" if tagged else "")
    cancel=("""
      if (flush) count=0;
      else if (kill) begin
        for(j=0;j<count;j++) if(epochs[j]==kill_epoch && seqs[j]==kill_seq) begin
          for(k=j;k+1<count;k++) begin words[k]=words[k+1];due[k]=due[k+1];epochs[k]=epochs[k+1];seqs[k]=seqs[k+1];end
          count=count-1;
        end
      end
""" if tagged else "")
    save_tag="epochs[count]=req_epoch; seqs[count]=req_seq;" if tagged else ""
    return f"""module { 'tagged_fifo' if tagged else 'elastic_pipe' }(
  input logic clk,rst_n, req_valid,
  output logic req_ready,
  input logic [7:0] req_data,
  output logic rsp_valid,
  input logic rsp_ready,
  output logic [7:0] rsp_data,
{tags}  input logic unused
);
  int cycle=0, n=0, offer_wait=0;
  int req_stall=0, latency=1;
  bit zero=0, corrupt=0, unstable=0, no_response=0,tag_gap=0,tag_replay=0,tag_stale=0;
  logic [7:0] words[0:3];
  int due[0:3];
  logic [63:0] epochs[0:3], seqs[0:3];
  initial begin
    void'($value$plusargs("REQ_STALL=%d",req_stall));
    void'($value$plusargs("DUT_LAT=%d",latency));
    zero=$test$plusargs("ZERO");
    corrupt=$test$plusargs("CORRUPT");
    unstable=$test$plusargs("RSP_UNSTABLE");
    no_response=$test$plusargs("NO_RESPONSE");
    tag_gap=$test$plusargs("TAG_GAP");
    tag_replay=$test$plusargs("TAG_REPLAY");
    tag_stale=$test$plusargs("TAG_STALE");
  end
  always_comb begin
    rsp_valid=n!=0 && cycle>=due[0] && !no_response;
    rsp_data=n!=0?words[0]:0;
    if(corrupt) rsp_data=rsp_data ^ 8'h01;
    if(unstable) rsp_data=rsp_data ^ 8'(cycle);
{outputs}
    req_ready=(offer_wait>=req_stall)&&(n<4||(rsp_valid&&rsp_ready));
    if(zero) begin
      req_ready=rsp_ready && offer_wait>=req_stall;
      rsp_valid=req_ready && req_valid;
      rsp_data=req_data;
    end
  end
  // Blocking local next-state, then nonblocking state update so clocking
  // samples never see a partially updated queue on the real DUT edge.
  always @(posedge clk or negedge rst_n) begin : advance
    int count,j,k;
    if(!rst_n) begin
      cycle<=0; n<=0; offer_wait<=0;
    end else begin
      count=n;
      cycle<=cycle+1;
      if(req_valid && !req_ready) offer_wait<=offer_wait+1;
      else offer_wait<=0;
      if(!zero) begin
{cancel}
        // Consume the response that actually existed before this edge.
        if(rsp_valid && rsp_ready && count>0) begin
          for(k=0;k+1<count;k++) begin words[k]=words[k+1];due[k]=due[k+1];epochs[k]=epochs[k+1];seqs[k]=seqs[k+1];end
          count=count-1;
        end
        if(req_valid && req_ready && count<4) begin
          words[count]=req_data;due[count]=cycle+latency;{save_tag}
          count=count+1;
        end
      end
      n<=count;
    end
  end
endmodule
"""

def config(tagged):
    v=dict(mode="ordered_tagged" if tagged else "ordered_untagged",
           request_valid="req_valid", request_ready="req_ready",
           response_valid="rsp_valid", response_ready="rsp_ready",
           request_payload=["req_data"], response_payload=["rsp_data"],
           capacity=4,wait_ready=128,wait_available=500,wait_consume=128)
    if tagged:v.update(request_epoch="req_epoch",request_seq="req_seq",
        response_epoch="rsp_epoch",response_seq="rsp_seq",flush="flush",kill="kill",
        kill_epoch="kill_epoch",kill_seq="kill_seq")
    return v

def invoke(argv,cwd,success=True,timeout=120):
    r=subprocess.run([str(x) for x in argv],cwd=cwd,text=True,capture_output=True,timeout=timeout)
    assert (r.returncode==0)==success,(argv,r.returncode,r.stdout[-5000:],r.stderr[-9000:])
    return r

def project(cli,work,tagged):
    stem="tagged_fifo" if tagged else "elastic_pipe"
    source=work/(stem+".sv");source.write_text(rtl(tagged),encoding="utf8")
    declaration=work/(stem+".json");declaration.write_text(json.dumps(config(tagged)))
    dest=work/(stem+"_project")
    result=invoke([cli,"project-ir","create",source,dest,"--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low","--elastic",declaration],work)
    doc=json.loads(result.stdout)
    assert doc==json.loads((dest/"svut.project.json").read_text())
    ports={p["name"]:p["id"] for p in doc["ports"]}
    channel=doc["channels"][0]
    assert channel["mode"]==config(tagged)["mode"]
    for k,v in config(tagged).items():
        if k in ports:continue
        if k in ("mode","capacity","wait_ready","wait_available","wait_consume"):assert channel["protocol"][k]==v
        elif isinstance(v,list):assert channel["protocol"][k]==[ports[x] for x in v]
        else:assert channel["protocol"][k]==ports[v]
    assert len(doc["obligations"])==1 and doc["obligations"][0]["port_id"]==ports["rsp_data"]
    assert doc["obligations"][0]["independent_obligations"]
    assert any(c["kind"]=="elastic_handshake_phases" for c in doc["coverage"])
    monitor=(dest/"tb/env/dut_monitor.sv").read_text()
    driver=(dest/"tb/env/dut_driver.sv").read_text()
    scb=(dest/"tb/env/dut_scb.sv").read_text()
    assert "p08_cancel_all" in monitor and "register_output(\"default\",0,tick,sample)" in monitor
    assert "dut_scb::emit_event(\"ACCEPT\"" in monitor
    assert "elastic_require(\"rsp_data\");" in scb
    env=(dest/"tb/env/dut_env.sv").read_text()
    assert "mon.p08_check_driver_count(drv.p08_accepted_cnt)" in env
    assert 'p08_issue("DRIVER_COUNT",null,null)' in monitor
    assert env.index("mon.p08_check_driver_count") < env.index("observer_pass = mon.observer_ok()")
    assert "vif.mon_cb.req_v" in driver
    assert ("P08_LIMITATION" in monitor)==(not tagged)
    if tagged:
        assert "GAP" in monitor and "REPLAY" in monitor and "STALE" in monitor
    else:
        assert "sample.rsp_seq" not in monitor
    # Independent schema validation and regenerability. No directory is created
    # by malformed declarations; no old source is overwritten.
    clone=work/(stem+"_regenerated")
    cloned=json.loads(invoke([cli,"project-ir","generate",dest/"svut.project.json",clone],work).stdout)
    assert cloned["project_id"]==doc["project_id"]
    assert cloned["channels"]==doc["channels"]
    for fname in ("dut_monitor.sv","dut_driver.sv","dut_scb.sv","dut_rm.sv"):
        assert (clone/"tb/env"/fname).read_bytes()==(dest/"tb/env"/fname).read_bytes()
    return source,dest,doc

def audit_case(cli,work,mode="ordered_untagged",verdict="COMPLETE",*,accepted=2,cancelled=0,complete=2,available=2,offered=2,required=2,checked=2,errors=0,extra=""):
    """Audit counter/schema negatives, separate from real generated SV tests."""
    phase=f"[P08_MODE] {mode}; one request/one response; cancel-before-accept-before-response\n"
    summary=f"[P08_SUMMARY] MODE={mode} OFFERED={offered} ACCEPTED={accepted} AVAILABLE={available} COMPLETE={complete} CANCELLED={cancelled} PENDING={accepted-cancelled-complete} WAIT_READY=0 WAIT_AVAILABLE=0 WAIT_CONSUME=0 ERRORS={errors}\n"
    f06=f"[SVUT_OBLIGATION_V1] CH=default BEAT=0 FIELD=rsp_data REQUIRED={required} CHECKED={checked} MISSED={required-checked} UNKNOWN=0 DIFF=0 UNREACHED=0 WAIVED=0 MASK=ff REASON=-\n[SVUT_OBLIGATIONS_END_V1] COUNT=1\n"
    output=phase+extra+summary+f06+"[TB_TOP] SIMULATION PASS\n"
    log=work/"audit.log";log.write_text(output)
    result=json.loads(invoke([cli,"audit",log,"--json"],work,verdict=="COMPLETE").stdout)
    assert result["verdict"]==verdict,(result,output)
    if verdict!="INVALID":
        assert result["elastic"]["accepted"]==accepted
        assert result["elastic"]["cancelled"]==cancelled
    return result

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("cli",type=Path);ap.add_argument("--studio",type=Path);ap.add_argument("--static",action="store_true")
    ap.add_argument("--work",type=Path)
    args=ap.parse_args();cli=args.cli.resolve()
    temporary=tempfile.TemporaryDirectory(prefix="svut-p08-") if not args.work else None
    work=args.work.resolve() if args.work else Path(temporary.name)
    work.mkdir(parents=True,exist_ok=True)
    for tagged in (False,True):
        src,dest,doc=project(cli,work,tagged)
        if args.static:
            assert importlib.util.find_spec("pyslang"),"pyslang unavailable: formal static evidence not run"
            lint=invoke([sys.executable,"-B",ROOT/"benchmarks/lint.py"],dest/"sim")
            print("formal full production SV+SVA L0:",dest.name,lint.stdout.strip(),flush=True)
        if args.studio:
            result=invoke([args.studio.resolve(),"--project-ir",dest],work)
            assert json.loads(result.stdout)==doc
            invoke([args.studio.resolve(),"--self-test",dest],work)
        if not tagged:
            negative=[
                ("mode","id_ordered"),("capacity",0),("wait_consume",-1),("wait_ready",1.5),
                ("request_valid","rsp_valid"),("request_ready","req_data"),("response_valid","req_ready"),
                ("request_payload",["req_valid"]),("response_payload",[]),("request_epoch","req_data"),
                ("kill","unused"),("extra",True)]
            raw=config(False)
            for num,(field,value) in enumerate(negative):
                bad=copy.deepcopy(raw);bad[field]=value
                file=work/"bad.json";file.write_text(json.dumps(bad))
                output=work/("bad"+str(num))
                invoke([cli,"project-ir","create",src,output,"--clk","clk","--rst","rst_n","--elastic",file],work,False)
                assert not output.exists()
        else:
            for num,field in enumerate(("request_epoch","response_seq","kill_epoch","kill_seq")):
                bad=config(True);del bad[field];file=work/"bad.json";file.write_text(json.dumps(bad))
                output=work/("invalid_tag"+str(num))
                invoke([cli,"project-ir","create",src,output,"--clk","clk","--rst","rst_n","--elastic",file],work,False)
                assert not output.exists()
    audit_case(cli,work)
    audit_case(cli,work,verdict="INVALID",required=1,checked=1)
    audit_case(cli,work,verdict="INVALID",complete=1,checked=2)
    audit_case(cli,work,verdict="INCOMPLETE",accepted=2,cancelled=2,complete=0,available=0,required=0,checked=0)
    audit_case(cli,work,verdict="INCOMPLETE",checked=0)
    audit_case(cli,work,verdict="FAIL",extra="[FLOW_ISSUE] KIND=RSP_UNSTABLE CYCLE=1 EPOCH=0 SEQ=1\n",errors=1)
    audit_case(cli,work,verdict="INVALID",errors=1)
    print("P08 native generation, stable roles, bad-binding refusal, independent denominator and audit checks passed")

if __name__=="__main__":main()
