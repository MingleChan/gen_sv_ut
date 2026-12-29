"""F07 project/scene-bound artifact and real F08 matcher integration.
Only this controlled compare-log path is diagnostic, not vendor formal signoff.
"""
from pathlib import Path
import copy
import hashlib
import json
import subprocess
import sys
import tempfile

cli,iverilog,vvp=(str(Path(x).resolve()) for x in sys.argv[1:4])


def run(*cmd,good=True):
    p=subprocess.run(list(map(str,cmd)),text=True,capture_output=True,timeout=40)
    assert (p.returncode==0)==good,(cmd,p.returncode,p.stdout,p.stderr)
    return p


def write(path,j):
    path.write_text(json.dumps(j,ensure_ascii=False,separators=(",",":")))


def bits(v,w=8):
    return format(v&((1<<w)-1),f"0{w}b")


def fmt(w=8,f=2):
    return dict(width=w,fraction=f,encoding="twos-complement")


def quant(w,loc):
    return {**fmt(w), "round":"RNE","overflow":"reject","truncate":loc}


with tempfile.TemporaryDirectory(prefix="F07 canonical fixed point ") as d:
    root=Path(d);rtl=root/"qadd.sv";project=root/"project"
    rtl.write_text("""module qadd (input logic clk,rst_n,in_valid,
        input logic signed [7:0] a,b,perturb,output logic signed [7:0] dout);
        assign dout = a+b+perturb;
    endmodule
    """)
    run(cli,"project-ir","create",rtl,project,"--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low")
    ir=json.loads((project/"svut.project.json").read_text());param=ir["dut"]["parameter_set_id"]
    ports={p["name"]:p for p in ir["ports"]}
    scene_file=root/"scene.stim";bundle=root/"bundle"
    scene_file.write_text("""reset=1
idle=1
active=1 pin.in_valid=1 pin.a=-3 pin.b=1 pin.perturb=1
active=1 pin.in_valid=1 pin.a=7 pin.b=2 pin.perturb=1
idle=2
""")
    run(cli,"scenario",scene_file,"--project",project,"--seed","00042","-o",bundle)
    spec={"schema":"svut.fixed-point.v1","operands":[{"id":"lhs",**fmt()},{"id":"rhs",**fmt()}],
        "stages":[{"id":"sum","op":"add","lhs":"lhs","rhs":"rhs","sign_extension":"sign",
        "intermediate":quant(12,"after_operation"),"result":quant(8,"after_intermediate")}],
        "output":"sum","on_unknown":"fail","on_divide_zero":"fail","tolerance":{"mode":"ulp","ulp":"1"}}
    specfile=root/"spec.json";write(specfile,spec)
    request={"schema":"svut.fixed-point.scene-input.v1","parameter_set_id":param,
        "channel_id":ir["channels"][0]["id"],"field":"dout","port_id":ports["dout"]["id"],
        "operand_ports":{"lhs":ports["a"]["id"],"rhs":ports["b"]["id"]},
        # Runtime coordinates are explicit controlled diagnostic keys; the
        # offline row does not pretend that scene row equals input_seq.
        "rows":[dict(channel="default",epoch="1",input_seq="17",beat="0",scene_row="2"),
                dict(channel="default",epoch="1",input_seq="23",beat="0",scene_row="3")]}
    source=root/"mapping.json";write(source,request)
    p=run(cli,"fixed-point","golden",project,bundle,specfile,source)
    golden=root/"golden.json";golden.write_text(p.stdout)
    data=json.loads(p.stdout)
    assert data["schema"]=="svut.golden.v1" and data["parameter_set_id"]==param
    assert data["scenario_seed"]=="00042" and data["rows"][0]["input_seq"]=="17"
    assert [row["expected_bits"]for row in data["rows"]]==[bits(-2),bits(9)]
    assert data["producer"]["schema"]=="svut.fixed-point.producer.v1"
    assert all(row["mask"]=="11111111" and row["signed"] is True and row["fixed_point"]["fraction"]==2 and
               row["fixed_point"]["tolerance"]==spec["tolerance"] for row in data["rows"])
    # A genuine RTL simulation of the source DUT yields actual values one
    # ULP from the F07 model, without using the F07 C++ expected bits.
    tb=root/"tb.sv";tb.write_text("""module test;
    logic clk=0,rst_n=1,in_valid=1;
    logic signed [7:0] a,b,perturb=1,dout;
    qadd dut(.*);
    initial begin a=-3;b=1; #1;$display("ACT %b",dout);
      a=7;b=2;#1;$display("ACT %b",dout);$finish;end
    endmodule
    """)
    run(iverilog,"-g2012","-s","test","-o",root/"sim",rtl,tb)
    actual=[line.split()[1] for line in run(vvp,root/"sim").stdout.splitlines() if line.startswith("ACT ")]
    assert actual==[bits(-1),bits(10)]
    digest=hashlib.sha256(golden.read_bytes()).hexdigest()
    def evidence(actual_bits,log,omit=False,duplicate=False):
        meta={"run_id":"r1","task_id":"tc_00042","param_group":param,
              "scene_layout_sha256":data["scene_layout_sha256"],"golden_sha256":digest}
        lines=["[SVUT_F08_BEGIN_V1] "+json.dumps(meta,separators=(",",":"))]
        records=[]
        for gold,raw in zip(data["rows"],actual_bits):
            key={k:gold[k] for k in ("param_group","channel","epoch","input_seq","beat","field","width","mask")}
            records.append(dict(kind="REGISTER",**key,state="required",reason_hex="-"))
            if not (omit and gold is data["rows"][-1]):
                records.append(dict(kind="ACTUAL",**key,actual_bits=raw))
        if duplicate:records.append(dict(records[-1]))
        for i,record in enumerate(records,1):
            lines.append("[SVUT_F08_ROW_V1] "+json.dumps(dict(record_seq=i,**record),separators=(",",":")))
        lines.append("[SVUT_F08_END_V1] COUNT="+str(len(records)))
        log.write_text("\n".join(lines)+"\n")
    log=root/"capture.log"
    def compare(raw,good=True,**kwargs):
        evidence(raw,log,**kwargs)
        out=run(cli,"golden","compare-log",project,bundle,golden,log,"--run","r1","--task","tc_00042",good=good)
        obj=json.loads(out.stdout)
        assert obj.get("formal_signoff") is False,obj
        return obj
    good=compare(actual)
    assert good["audit"]=="COMPLETE" and good["checked"]==2 and good["diff"]==0,good
    assert all(row["status"]=="TOLERANCE_MATCH" for row in good["samples"]),good
    outside=compare([actual[0],bits(11)],good=False) # 2 ULP > exact threshold
    assert outside["audit"]=="FAIL" and outside["diff"]==1 and any(row["status"]=="DIFF" for row in outside["samples"]),outside
    unknown=compare([actual[0],"xxxxxxxx"],good=False)
    assert unknown["audit"]=="FAIL" and unknown["unknown"]==1 and any(row["status"]=="UNKNOWN" for row in unknown["samples"]),unknown
    missing=compare(actual,good=False,omit=True)
    assert missing["audit"]!="COMPLETE" and missing["missed"]==1,missing
    repeated=compare(actual,good=False,duplicate=True)
    assert repeated["audit"]!="COMPLETE",repeated

    # Refuse malformed exact identity, unsigned/sign-ambiguous mapping,
    # reset/idle rows, source declaration faults and stale actual scene.
    for change in ["wrong_parameter","wrong_channel","wrong_field","wrong_width","reset_row","duplicate","noncanonical_seq","unsigned_operand"]:
        wrong=copy.deepcopy(request)
        if change=="wrong_parameter":wrong["parameter_set_id"]="old"
        if change=="wrong_channel":wrong["channel_id"]="invalid"
        if change=="wrong_field":wrong["field"]="a"
        if change=="wrong_width":wrong["port_id"]=ports["in_valid"]["id"]
        if change=="reset_row":wrong["rows"][0]["scene_row"]="0"
        if change=="duplicate":wrong["rows"].append(wrong["rows"][0])
        if change=="noncanonical_seq":wrong["rows"][0]["input_seq"]="017"
        if change=="unsigned_operand":wrong["operand_ports"]["lhs"]=ports["in_valid"]["id"]
        write(source,wrong)
        failed=run(cli,"fixed-point","golden",project,bundle,specfile,source,good=False)
        assert json.loads(failed.stdout)["status"]=="INVALID"
    write(source,request)
    memh=bundle/"scenario.memh";initial=memh.read_text();memh.write_text(initial+"0\n")
    assert json.loads(run(cli,"fixed-point","golden",project,bundle,specfile,source,good=False).stdout)["status"]=="INVALID"
    memh.write_text(initial)
print("F07 canonical signed scene golden export + diagnostic F08 real matcher PASS")
