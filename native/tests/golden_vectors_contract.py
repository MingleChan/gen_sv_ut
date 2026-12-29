"""F08 controlled comparison contract tests: actual canonical IR and actual
S13 compiler, synthetic sideband only for deterministic parser/matcher negatives.
Production actual generated monitor/SCB simulation is a separate acceptance.
"""
import json, pathlib, subprocess, sys, tempfile
cli=str(pathlib.Path(sys.argv[1]).resolve())
def call(*args,ok=True):
    p=subprocess.run([cli,*map(str,args)],capture_output=True,text=True,timeout=90)
    assert (p.returncode==0)==ok,(args,p.returncode,p.stdout[-3000:],p.stderr[-3000:])
    return json.loads(p.stdout) if p.stdout.lstrip().startswith("{") else None
def put(path,data):path.write_text(json.dumps(data,ensure_ascii=False,indent=2),encoding="utf-8")
with tempfile.TemporaryDirectory(prefix="f08-中文 ") as td:
    root=pathlib.Path(td);rtl=root/"dut.sv";proj=root/"project";bundle=root/"scenario"
    rtl.write_text("""module fifo(input logic clk,rst_n,req_valid,rsp_ready,input logic signed [128:0] req_data,
    output logic req_ready,rsp_valid,output logic signed [128:0] rsp_data);
    assign req_ready=rsp_ready; assign rsp_valid=req_valid; assign rsp_data=req_data; endmodule
    """)
    conf=root/"config.json";put(conf,{"mode":"ordered_untagged","request_valid":"req_valid","request_ready":"req_ready",
        "response_valid":"rsp_valid","response_ready":"rsp_ready","request_payload":["req_data"],
        "response_payload":["rsp_data"],"capacity":2,"wait_ready":5,"wait_available":6,"wait_consume":5})
    call("project-ir","create",rtl,proj,"--clk","clk","--rst","rst_n","--elastic",conf)
    scene=root/"scene.stim";scene.write_text("pin.req_valid=1 pin.rsp_ready=1 pin.req_data=1\nidle=2\n")
    layout=call("scenario",scene,"--project",proj,"--seed","00042","-o",bundle)
    bind=call("golden","binding",proj,bundle)
    port=next(p for p in bind.pop("ports") if p["field"]=="rsp_data")
    assert bind["schema"]=="svut.golden.v1" and bind["scene_layout_sha256"]==layout["layout_sha256"] and bind["scenario_seed"]=="00042"
    assert port["width"]==129 and port["signed"] is True
    group=bind["parameter_set_id"]
    mask="1"*128+"0"
    def row(epoch,seq,beat=0,state="required",bits="0"*129,reason=None):
        return {"param_group":group,"channel":"default","epoch":str(epoch),"input_seq":str(seq),"beat":str(beat),
                **port,"mask":mask,"state":state,"expected_bits":bits,"waiver_reason":reason}
    # Same input sequence across epoch, arbitrary row order, very wide exact
    # bits including selected masked-off X accepted but selected X rejected.
    first=row(1,7);second=row(2,7,bits="0"*128+"x");waived=row(2,8,1,state="waived",bits=None,reason="reserved 规格")
    rows=[second,waived,first]
    vectors=root/"golden.json"
    def write_vectors(rs=rows,meta=None):
        data=dict(bind if meta is None else meta);data["rows"]=rs;put(vectors,data)
    write_vectors();validated=call("golden","validate",proj,bundle,vectors)
    digest=validated["golden_sha256"]
    capture=root/"capture.log"
    def rec(kind,r,actual=None,state=None):
        obj={k:r[k] for k in ("param_group","channel","epoch","input_seq","beat","field","width","mask")}
        obj["kind"]=kind
        if kind=="REGISTER":
            obj["state"]=r["state"] if state is None else state
            obj["reason_hex"]=r["waiver_reason"].encode().hex() if r["waiver_reason"] else "-"
        if kind=="ACTUAL":obj["actual_bits"]=actual
        return obj
    cancel=row(1,9)
    records=[rec("REGISTER",first),rec("REGISTER",cancel),rec("CANCEL",cancel),
        rec("ACTUAL",first,"0"*128+"z"),rec("REGISTER",second),rec("ACTUAL",second,"0"*128+"x"),
        rec("REGISTER",waived)]
    def emit(items=records,complete=True,task="tc_00042"):
        begin={"run_id":"r1","task_id":task,"param_group":group,"scene_layout_sha256":bind["scene_layout_sha256"],"golden_sha256":digest}
        lines=["[SVUT_F08_BEGIN_V1] "+json.dumps(begin,separators=(",",":"))]
        for n,item in enumerate(items,1):
            lines.append("[SVUT_F08_ROW_V1] "+json.dumps(dict(item,record_seq=n),separators=(",",":")))
        if complete:lines.append("[SVUT_F08_END_V1] COUNT="+str(len(items)))
        capture.write_text("\n".join(lines)+"\n")
    def compare(ok=True):
        return call("golden","compare-log",proj,bundle,vectors,capture,"--run","r1","--task","tc_00042",ok=ok)
    emit();actual=compare()
    assert actual["audit"]=="COMPLETE" and actual["formal_signoff"] is False
    assert actual["required"]==2 and actual["checked"]==2 and actual["waived"]==1 and actual["cancelled"]==1
    # Duplicate golden and missing/mismatched expected rows must block.
    write_vectors(rows+[first]);call("golden","validate",proj,bundle,vectors,ok=False)
    write_vectors([second,waived]);digest=call("golden","validate",proj,bundle,vectors)["golden_sha256"];emit()
    assert compare(False)["audit"]!="COMPLETE"
    write_vectors(rows+[row(2,100)]);digest=call("golden","validate",proj,bundle,vectors)["golden_sha256"];emit()
    assert compare(False)["audit"]!="COMPLETE"
    wrong=dict(bind,parameter_version="0"*64);write_vectors(rows,wrong);call("golden","validate",proj,bundle,vectors,ok=False)
    stale=dict(bind,scene_layout_sha256="0"*64);write_vectors(rows,stale);call("golden","validate",proj,bundle,vectors,ok=False)
    write_vectors([dict(second,width=128),waived,first]);call("golden","validate",proj,bundle,vectors,ok=False)
    write_vectors([dict(second,expected_bits="0"*130),waived,first]);call("golden","validate",proj,bundle,vectors,ok=False)
    write_vectors();digest=call("golden","validate",proj,bundle,vectors)["golden_sha256"]
    emit(records+[rec("ACTUAL",first,"0"*129)]);assert compare(False)["audit"]!="COMPLETE"
    emit([r for r in records if r!=rec("ACTUAL",second,"0"*128+"x")]);assert compare(False)["audit"]!="COMPLETE"
    emit([dict(r,actual_bits="x"+"0"*128) if r.get("kind")=="ACTUAL" and r["epoch"]=="1" else r for r in records]);assert compare(False)["audit"]=="FAIL"
    emit(records+[rec("REGISTER",row(2,99,2),state="unreached")]);assert compare(False)["audit"]!="COMPLETE"
    emit(complete=False);assert compare(False)["audit"]!="COMPLETE"
    emit(task="other_task");assert compare(False)["audit"]!="COMPLETE"
    print("F08 controlled matcher arbitrary order/epoch/129-bit mask/waiver/cancel and duplicate/missing/unconsumed/wrong identity negatives PASS")
