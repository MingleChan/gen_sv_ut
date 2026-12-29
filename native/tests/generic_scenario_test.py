"""S13 actual generated projects, generic layouts and real physical replay.
Complete class TB static elaboration and dynamic generated-interface/DUT
harness are separate results; local replay is not UVS/F06 signoff."""
import argparse, hashlib, json, os, pathlib, shutil, subprocess, tempfile
p=argparse.ArgumentParser()
p.add_argument("cli",type=pathlib.Path);p.add_argument("repo",type=pathlib.Path)
p.add_argument("--static",action="store_true");p.add_argument("--verilator",type=pathlib.Path)
p.add_argument("--evidence",type=pathlib.Path);p.add_argument("--elastic-boundaries-only",action="store_true")
a=p.parse_args();cli=a.cli.resolve();repo=a.repo.resolve();records=[]
def run(*args,cwd=None,ok=True,label=None,timeout=240):
    cmd=list(map(str,args));print(">",*cmd,flush=True)
    r=subprocess.run(cmd,cwd=cwd,text=True,capture_output=True,timeout=timeout)
    if label:records.append(dict(case=label,command=cmd,rc=r.returncode,stdout=r.stdout,stderr=r.stderr))
    assert (r.returncode==0)==ok,(label,cmd,r.returncode,r.stdout[-1500:],r.stderr[-1500:]);return r
def good(*args,**kw):return run(cli,*args,**kw)
def digest(data):return hashlib.sha256(data).hexdigest()
def snapshot(root):return {str(f.relative_to(root)):(digest(f.read_bytes()),f.stat().st_mtime_ns)for f in root.rglob("*")if f.is_file()}
def decoded(layout,line):
    value=int(line,16);return {f["name"]:(value>>f["offset"])&((1<<f["width"])-1)for f in layout["fields"]}
def width_of(layout,name):return next(f["width"]for f in layout["fields"]if f["name"]==name)
def write(path,data):path.write_text(data,encoding="utf-8")
cases=[
 dict(name="alu",top="demo_alu",rtl=(repo/"examples/demo_alu.sv").read_text(),ports={"valid_i":1,"opcode_i":1,"data_a_i":16,"data_b_i":16},out="result_o",valid="valid_o",width=16,
 rows=[dict(valid_i=1,opcode_i=0,data_a_i=1,data_b_i=16),dict(valid_i=1,opcode_i=1,data_a_i=0x8000,data_b_i=1)],expected=[17,0x8001]),
 dict(name="unequal",top="unequal",rtl="""module unequal(input logic clk,rst_n,go,input logic [4:0] opcode,
 input logic [2:0] x,input logic [6:0] y,input logic [16:0] z,output logic done,output logic [31:0] result);
 always_ff @(posedge clk or negedge rst_n) if(!rst_n)begin done<=0;result<=0;end
 else begin done<=go;result<=32'(opcode)+32'(x)+32'(y)+32'(z);end endmodule
 """,ports={"go":1,"opcode":5,"x":3,"y":7,"z":17},out="result",valid="done",width=32,
 rows=[dict(go=1,opcode=31,x=7,y=127,z=65535),dict(go=1,opcode=0,x=0,y=0,z=131071)],expected=[65700,131071]),
 dict(name="wide",top="wide",rtl="""module wide(input logic clk,rst_n,en,input logic signed [64:0] lhs,input logic [128:0] rhs,
 output logic out_v,output logic [128:0] q);
 always_ff @(posedge clk or negedge rst_n) if(!rst_n) begin out_v<=0;q<=0;end
 else begin out_v<=en;q<=rhs^{64'b0,lhs};end endmodule
 """,ports={"en":1,"lhs":65,"rhs":129},out="q",valid="out_v",width=129,
 rows=[dict(en=1,lhs=-1,rhs=(1<<128)|1),dict(en=1,lhs=-(1<<64),rhs=(1<<128)|0xff)],expected=[((1<<128)|1)^((1<<65)-1),((1<<128)|0xff)^(1<<64)]),
 dict(name="fifo",top="fifo_nop",rtl="""module fifo_nop(input logic clk,rst_n,push,pop,input logic [7:0] word_i,
 output logic full,empty,output logic popped,output logic [7:0] word_o);
 logic [7:0] storage[0:1];logic rd,wr;logic [1:0] count;
 assign full=count==2;assign empty=count==0;
 always_ff @(posedge clk or negedge rst_n) if(!rst_n)begin rd<=0;wr<=0;count<=0;popped<=0;word_o<=0;end
 else begin popped<=pop&&!empty;
   if(push&&!full)begin storage[wr]<=word_i;wr<=~wr;end
   if(pop&&!empty)begin word_o<=storage[rd];rd<=~rd;end
   case({push&&!full,pop&&!empty})2'b10:count<=count+1;2'b01:count<=count-1;default:;endcase
 end endmodule
 """,ports={"push":1,"pop":1,"word_i":8},out="word_o",valid="popped",width=8,
 rows=[dict(push=1,pop=0,word_i=11),dict(push=1,pop=0,word_i=22),dict(push=0,pop=1,word_i=0),dict(push=0,pop=1,word_i=0)],expected=[11,22]),
 dict(name="ready",top="ready_pin",rtl="""module ready_pin(input logic clk,rst_n,request,consume,input logic [9:0] payload,
 output logic ready,response,output logic [9:0] data_o);
 assign ready=consume;
 always_ff @(posedge clk or negedge rst_n) if(!rst_n)begin response<=0;data_o<=0;end
 else begin response<=request&&ready;if(request&&ready)data_o<=payload;end endmodule
 """,ports={"request":1,"consume":1,"payload":10},out="data_o",valid="response",width=10,
 rows=[dict(request=1,consume=0,payload=0x2aa),dict(request=1,consume=1,payload=0x2aa),dict(request=1,consume=1,payload=0x155)],expected=[0x2aa,0x155]),
]
def stmt(row):return "active=1 "+" ".join("pin."+k+"="+str(v)for k,v in row.items())
def pyslang_project(project,label):
    from pyslang.driver import Driver
    cwd=pathlib.Path.cwd()
    try:
        os.chdir(project/"sim");d=Driver();d.addStandardArgs()
        assert d.parseCommandLine("slang --top tb_top --timescale 1ns/1ps -DUT_ENABLE_SVA -f ../rtl/rtl.f -f ../tb/tb.f")
        assert d.processOptions() and d.parseAllSources()
        c=d.createCompilation();d.reportCompilation(c,False);assert d.reportDiagnostics(False)
        assert [x.name for x in c.getRoot().topInstances]==["tb_top"]
        records.append(dict(case=label,scope="actual complete native class TB static L0",passed=True))
    finally:os.chdir(cwd)
def dynamic(project,rtl,bundle,layout,case,root,bad_bundle=None):
    with tempfile.TemporaryDirectory(prefix="s13-vlt-")as td:
        work=pathlib.Path(td)
        decoder=project/"tb/env/dut_scenario.svh"
        production=[(project/"tb/env/dut_if.sv","dut_if.sv"),(decoder,"dut_scenario.svh"),(rtl,"top.sv")]
        # Canonical P08 now includes the real S05/S07 decoder companion even
        # for a legacy absolute/wait replay. Copy the generated dependency
        # byte-for-byte; do not strip the include or substitute a test stub.
        if '`include "dut_scenario_events.svh"' in decoder.read_text():
            program=decoder.parent/"dut_scenario_events.svh"
            assert program.is_file()
            production.append((program,program.name))
        for src,name in production:
            shutil.copyfile(src,work/name);assert (work/name).read_bytes()==src.read_bytes()
        doc=json.loads((project/"svut.project.json").read_text())
        conn=", ".join("."+x["name"]+"(vif."+x["name"]+")"for x in doc["ports"])
        check="\n".join(f"        {i}: if(vif.{case['out']} !== {case['width']}'h{v:x}) $fatal(1,\"DUT actual result mismatch index {i}\");"for i,v in enumerate(case["expected"]))
        testbench=f"""module s13_harness;
timeunit 1ns;timeprecision 1ps;
logic clk=0;always #5 clk=~clk;
dut_if vif(clk);
{case['top']} dut({conn});
int observed=0;
always @(negedge clk) if(!vif.is_reset_active() && vif.{case['valid']}) begin
    case(observed)
{check}
        default: $fatal(1,"extra actual DUT output");
    endcase
    observed++;
end
initial begin
    vif.drive_reset_values();
    vif.apply_async_reset(2);
    vif.wait_reset_release();
    vif.s13_run_plusargs();
    repeat(6) @(negedge clk);
    #1;
    if(observed!={len(case['expected'])}) $fatal(1,"missing actual DUT output %0d",observed);
    $display("[S13 DYNAMIC DUT PASS] {case['name']} outputs=%0d",observed);
    $finish;
end
initial begin #1000000;$fatal(1,"S13 harness timed out");end
endmodule
"""
        write(work/"harness.sv",testbench)
        run(a.verilator.resolve(),"--binary","--timing","--assert","-Wno-fatal","-CFLAGS","-std=c++20","-j","1","--top-module","s13_harness","--Mdir","obj","-I.","dut_if.sv","top.sv","harness.sv",cwd=work,label=case["name"]+"_compile")
        exe=work/"obj/Vs13_harness";audit=root/(case["name"]+"-runtime.json")
        r=good("scenario","run",project,bundle,"--sim",exe,"--audit",audit,label=case["name"]+"_actual_run")
        assert "[S13 DYNAMIC DUT PASS]"in r.stdout
        actual=json.loads(audit.read_text());assert actual["rows"]==layout["total_cycles"] and actual["ticks"]==layout["maximum_runtime_ticks"]and actual["process_exit"]==0
        assert actual["build_profile"]=="explicit_external_harness" and actual["qualification"]=="stimulus_only"
        source=actual["trustIdentity"]
        assert not source["verified"] and source["origin"]["source"]=="scenario" and len(source["origin"]["categories"]["scenario"])==64
        assert actual["backend_seed_requested"] is None and actual["backend_seed_observed"] is None
        if bad_bundle:
            assert actual["accepted"]==1
            negative=root/"late-runtime.json"
            q=good("scenario","run",project,bad_bundle,"--sim",exe,"--audit",negative,ok=False,label="boundary_late_runtime")
            assert "Bounded wait_ready timed out" in q.stdout+q.stderr and not negative.exists()
        assert actual["runtime_fnv64"]==layout["runtime_fnv64"] and actual["layout_sha256"]==layout["layout_sha256"]
        if case["name"]=="wide":
            original=(bundle/"scenario.memh").read_text().splitlines()
            for name,lines,phrase in [
              ("missing",original[:-1],"Missing vector row"),
              ("extra",original+[original[0]],"Extra vector row"),
              ("overflow",["f"+original[0][1:]]+original[1:],"High bits exceed layout width"),
              ("changed", [original[0][:-1]+("1"if original[0][-1]!="1"else"2")]+original[1:],"Actual MEMH row digest differs")]:
                bad=work/(name+".memh");write(bad,"\n".join(lines)+"\n");audit_bad=work/(name+".json")
                opts={"MEMH":bad,"AUDIT":audit_bad,"LAYOUT":layout["layout_sha256"],"INTERFACE":layout["compiled_interface_sha256"],
                    "ROWS":layout["total_cycles"],"WIDTH":layout["word_bits"],"HASH":layout["runtime_fnv64"],"BUDGET":layout["maximum_runtime_ticks"],
                    "REQ_VALID":"-","REQ_READY":"-","RSP_READY":"-","FLUSH":"-","REQ_MASK":"0"}
                q=run(exe,*[f"+SVUT_SCENARIO_{k}={v}"for k,v in opts.items()],cwd=work,ok=False,label="runtime_bad_"+name)
                assert phrase in q.stdout+q.stderr,(name,q.stdout,q.stderr)
                assert not audit_bad.exists()
if a.elastic_boundaries_only:
    assert a.verilator, "joint real physical boundary requires Verilator"
    with tempfile.TemporaryDirectory(prefix="s13-ready-edge-")as td:
        root=pathlib.Path(td);rtl=root/"timing.sv";project=root/"project"
        write(rtl,"""module timing(input logic clk,rst_n,req_valid,rsp_ready,late,input logic [7:0] req_data,
            output logic req_ready,rsp_valid,output logic [7:0] rsp_data);
            int offer_wait;assign req_ready=offer_wait>=(late?4:3);
            always_ff @(posedge clk or negedge rst_n) if(!rst_n)begin offer_wait<=0;rsp_valid<=0;rsp_data<=0;end
            else begin if(req_valid&&!req_ready)offer_wait<=offer_wait+1;else begin offer_wait<=0;end
                rsp_valid<=req_valid&&req_ready;if(req_valid&&req_ready)rsp_data<=req_data;end
            endmodule
        """)
        declaration=root/"protocol.json";write(declaration,json.dumps(dict(mode="ordered_untagged",request_valid="req_valid",request_ready="req_ready",response_valid="rsp_valid",response_ready="rsp_ready",request_payload=["req_data"],response_payload=["rsp_data"],capacity=1,wait_ready=3,wait_available=4,wait_consume=4)))
        good("project-ir","create",rtl,project,"--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low","--elastic",declaration,label="joint_elastic_generate")
        pyslang_project(project,"joint_elastic_full_tb_static")
        def wait_bundle(name,late):
            src=root/(name+".stim");write(src,f"reset=1 repeat=2\nidle=1\nwait=3 pin.req_valid=1 pin.rsp_ready=1 pin.req_data=77 pin.late={late}\nidle=5\n")
            out=root/(name+"-bundle");return out,json.loads(good("scenario",src,"--project",project,"-o",out, label=name+"_compile").stdout)
        exact,l=wait_bundle("exact",0);late,_=wait_bundle("late",1)
        assert l["maximum_runtime_ticks"]==l["total_cycles"]+3 and l["wait_unit"]=="elapsed_sample_ticks_inclusive"
        dynamic(project,rtl,exact,l,dict(name="boundary_exact_ready",top="timing",out="rsp_data",valid="rsp_valid",width=8,expected=[77]),root,late)
    if a.evidence:a.evidence.write_text(json.dumps(records,ensure_ascii=False,indent=2)+"\n")
    print("S13 true READY at C0+3 accepted, C0+4 rejected (joint generated interface+DUT; full class static)")
    raise SystemExit(0)
with tempfile.TemporaryDirectory(prefix="S13 工程 real ")as td:
    root=pathlib.Path(td);projects=[]; bundles=[]
    for case in cases:
        name=case["name"];rtl=root/(name+".sv");write(rtl,case["rtl"]);project=root/(name+" project")
        good("project-ir","create",rtl,project,"-m",case["top"],"--clk","clk","--edge","posedge","--rst","rst_n","--rst_pol","low",label=name+"_generate")
        projects.append(project)
        assert (project/"tb/env/dut_scenario.svh").is_file()
        assert "s13_run_plusargs" in (project/"tb/tests/base_test.sv").read_text()
        assert "if (!scenario_active) drv.run()" in (project/"tb/env/dut_env.sv").read_text()
        text="reset=1 repeat=2\nidle=1\n"+"\n".join(map(stmt,case["rows"]))+"\nidle=3\n"
        source=root/(name+".stim");write(source,text);bundle=root/(name+" bundle");before=snapshot(project)
        layout=json.loads(good("scenario",source,"--project",project,"--seed","00042","-o",bundle,label=name+"_compile").stdout)
        bundles.append(bundle);assert snapshot(project)==before
        assert layout["schema"]=="svut.scenario.layout.v1" and layout["seed"]=="00042"
        assert layout["total_cycles"]==len(case["rows"])+6 and layout["maximum_runtime_ticks"]==layout["total_cycles"]
        assert all(width_of(layout,k)==w for k,w in case["ports"].items())
        assert set(f["name"] for f in layout["fields"] if f["role"]=="data")==set(case["ports"])
        assert layout["word_bits"]==sum(case["ports"].values())+19
        assert len({f["port_id"]for f in layout["fields"]if f["role"]=="data"})==len(case["ports"])
        assert layout["memh_sha256"]==digest((bundle/"scenario.memh").read_bytes())
        lines=(bundle/"scenario.memh").read_text().splitlines();assert len(lines)==layout["total_cycles"]
        assert all(len(line)==(layout["word_bits"]+3)//4 for line in lines)
        for i,expected in enumerate(case["rows"],3):
            sample=decoded(layout,lines[i]);assert sample["marker"]==1 and sample["active"]==1
            for signal,val in expected.items():assert sample[signal]==val&((1<<case["ports"][signal])-1),(name,signal,sample,val)
        preview=json.loads(good("scenario",source,"--project",project,"--seed","00042","--preview",label=name+"_preview").stdout)
        assert preview["layout"]==layout and preview["memh"]==(bundle/"scenario.memh").read_text()
        assert json.loads(good("scenario","verify",project,bundle,label=name+"_verify").stdout)==layout
        if a.static or a.verilator:pyslang_project(project,name+"_static")
        if a.verilator:dynamic(project,rtl,bundle,layout,case,root)
    wide=projects[2];b=bundles[2];layout=json.loads((b/"scenario.layout.json").read_text())
    assert next(x for x in layout["fields"]if x["name"]=="lhs")["signed"] is True
    assert width_of(layout,"rhs")==129
    good("scenario","verify",projects[1],b,ok=False,label="wrong_dut")
    corrupt=root/"corrupt";shutil.copytree(b,corrupt)
    raw=(corrupt/"scenario.memh").read_bytes().splitlines()[:-1]
    (corrupt/"scenario.memh").write_bytes(b"\n".join(raw)+b"\n")
    d=json.loads((corrupt/"scenario.layout.json").read_text());d["memh_sha256"]=digest((corrupt/"scenario.memh").read_bytes())
    write(corrupt/"scenario.layout.json",json.dumps(d));good("scenario","verify",wide,corrupt,ok=False,label="removed_row_with_changed_hash")
    for label,statement in [("overflow","pin.lhs=0x20000000000000000"),("output","pin.q=1"),("duplicate","lhs=1 pin.lhs=2"),("unknown","pin.missing=1"),("reset_conflict","reset=1 active=1"),("recovery","reset=1\nactive=1"),("wait_fixed","wait=2 active=1"),("row_limit","repeat=65536 idle=1 pin.rhs=0")]:
        path=root/(label+".stim");write(path,statement+"\n");out=root/(label+" target")
        good("scenario",path,"--project",wide,"-o",out,ok=False,label="reject_"+label);assert not out.exists()
    random_source=root/"random.stim";write(random_source,"repeat=8 pin.en=1 pin.lhs=rand pin.rhs=rand\n")
    def random_preview(seed):return json.loads(good("scenario",random_source,"--project",wide,"--seed",seed,"--preview").stdout)
    assert random_preview("18446744073709551615")==random_preview("18446744073709551615")
    assert random_preview("1")["memh"]!=random_preview("2")["memh"]
    good("scenario",random_source,"--project",wide,"--seed","18446744073709551616","--preview",ok=False,label="seed_overflow")
    csv=root/"wide.csv";write(csv,"tick,enable,operand,wide\n0,1,-1,0x100000000000000000000000000000001\n2,0,0,0\n")
    output=root/"import bundle";d=json.loads(good("vectors","import",csv,"--project",wide,"--format","csv","--map","clock=tick,en=enable,lhs=operand,rhs=wide","-o",output,label="wide_csv_import").stdout)
    v=(output/"scenario.memh").read_text().splitlines();assert len(v)==3 and decoded(d,v[0])["lhs"]==(1<<65)-1 and decoded(d,v[1])["active"]==0
    write(csv,"tick,enable,operand,wide\n0,1,1\n")
    good("vectors","import",csv,"--project",wide,"--format","csv","--map","clock=tick,en=enable,lhs=operand,rhs=wide","--preview",ok=False,label="bad_column")
    # Reserved synthetic controls and like-named actual input ports remain
    # separately addressable in both DSL/CSV and layout field IDs/keys.
    name_src=root/"names.sv";name_project=root/"names_project"
    # `wait` is an SV keyword; escaped names are outside the simple port contract.
    # Exercise three legal same-name collisions with explicit clock/reset binding.
    write(name_src,"module names(input logic clk,rst_n,reset,active,marker,output logic q);assign q=reset^active^marker;endmodule\n")
    good("project-ir","create",name_src,name_project,"--clk","clk","--rst","rst_n","--rst_pol","low")
    named=root/"names.stim";write(named,"active=1 pin.reset=1 pin.active=0 pin.marker=0\n")
    named_layout=json.loads(good("scenario",named,"--project",name_project,"--preview",label="names_distinct").stdout)
    fields=named_layout["layout"]["fields"];assert len({f["field_id"]for f in fields})==len({f["key"]for f in fields})==len(fields)
    value=int(named_layout["memh"].strip(),16);bits={f["key"]:(value>>f["offset"])&((1<<f["width"])-1)for f in fields}
    assert bits["pin.reset"]==1 and bits["control.reset"]==0 and bits["pin.active"]==0 and bits["control.active"]==1 and bits["pin.marker"]==0 and bits["control.marker"]==1
    write(csv,"clock,reset,active,pin.reset,pin.active,pin.marker\n0,0,1,1,0,0\n")
    named_csv=json.loads(good("vectors","import",csv,"--project",name_project,"--preview",label="names_csv_distinct").stdout)
    assert named_csv["memh"]==named_layout["memh"]
    cfg=json.loads(good("sync",wide).stdout);cfg["gui"]["stim"]=[dict(sig="rhs",typ="rand",val="")]
    edit=root/"stim.json";write(edit,json.dumps(cfg));good("patch",wide,edit,"--apply")
    r=good("scenario",random_source,"--project",wide,"-o",root/"conflict",ok=False,label="ownership_conflict")
    assert "ownership" in r.stderr and not(root/"conflict").exists()
if a.evidence:a.evidence.write_text(json.dumps(records,ensure_ascii=False,indent=2)+"\n")
print("S13 five actual DUTs generic binding, vector and immutable replay tests PASS",
      "static L0" if a.static or a.verilator else "static untested",
      "dynamic actual generated interface + DUT (not full class engine)" if a.verilator else "dynamic untested")
