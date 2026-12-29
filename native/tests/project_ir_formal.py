"""Formal native project generation and actual generated clocking behavior.
pyslang proof is static. Verilator proof uses unchanged production dut_if and
RTL with a small timed driver/monitor harness, not the full virtual-class TB.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ap=argparse.ArgumentParser()
ap.add_argument("cli",type=Path)
ap.add_argument("--studio",type=Path)
ap.add_argument("--verilator",type=Path)
ap.add_argument("--evidence",type=Path)
ap.add_argument("--timing-probe",type=Path)
ap.add_argument("--screenshot",type=Path)
args=ap.parse_args()
cli=args.cli.resolve()
records=[]
def run(*command,cwd=None,success=True,name=None,timeout=120):
    cmd=[str(x) for x in command]
    print(">",*cmd,flush=True)
    r=subprocess.run(cmd,cwd=cwd,text=True,capture_output=True,timeout=timeout)
    if name:
        records.append(dict(name=name,returncode=r.returncode,command=cmd,stdout=r.stdout,stderr=r.stderr))
    assert (r.returncode==0)==success,(cmd,r.returncode,r.stdout,r.stderr)
    return r

with tempfile.TemporaryDirectory(prefix="e06-中文 space ") as td:
    root=Path(td)
    leaf=root/"leaf folder"
    leaf.mkdir()
    nested_headers=leaf/"defs";nested_headers.mkdir()
    header=leaf/"defs.svh";header.write_text('`include "defs/local.svh"\n')
    local_header=nested_headers/"local.svh";local_header.write_text("`define E06_UNUSED_HEADER 1\n")
    helper=leaf/"helper design.sv"
    helper.write_text("""`include "defs.svh"
module helper #(parameter W=9)
    (input logic [W-1:0] a,b, output logic [W:0] result);
    assign result={1'b0,a}+{1'b0,b};
endmodule
""")
    top=root/"top design.sv"
    top.write_text("""module edge_dut #(parameter W=9)(
    input logic clk_a,clk_b,rst_n,valid_i,
    input logic [W-1:0] a,b,
    output logic valid_o,output logic [W:0] result);
    wire [W:0] sum;
    helper #(.W(W)) logic_sum(.a(a),.b(b),.result(sum));
    always_ff @(negedge clk_b or negedge rst_n)
       if(!rst_n) begin valid_o<=0;result<=0;end
       else begin valid_o<=valid_i;result<=sum;end
endmodule
""")
    child=leaf/"nested.f"
    child.write_text('"helper design.sv"\n')
    flist=root/"root list.f"
    flist.write_text('-F "leaf folder/nested.f"\n"top design.sv"\n')
    project=root/"generated project"
    valid=run(cli,"project-ir","create",flist,project,"-m","edge_dut",
        "--clk","clk_b","--edge","negedge","--rst","rst_n","--rst_pol","low","-P","W=13",name="native_create")
    doc=json.loads(valid.stdout)
    assert doc==json.loads((project/"svut.project.json").read_text())
    assert doc["clock_domains"][0]["name"]=="clk_b" and doc["clock_domains"][0]["edge"]=="negedge"
    assert doc["resets"][0]["polarity"]=="low"
    assert doc["channels"][0]["mode"]=="fixed_latency"
    assert any(r.get("kind")=="output_known" for r in doc["assertions"])
    assert any(r.get("kind")=="legacy_model_field_checks" for r in doc["obligations"])
    assert doc["coverage"]
    ports={p["name"]:p for p in doc["ports"]}
    assert ports["a"]["width"]["bits"]==13 and ports["result"]["width"]["bits"]==14
    lookup={x["id"]:x for x in doc["sources"]}
    assert [lookup[x]["path"] for x in doc["dut"]["source_order"]]==[str(helper),str(top)]
    assert {str(header),str(local_header)}<={x["path"] for x in doc["sources"] if x.get("kind")=="header"}
    rtl=(project/"rtl/rtl.f").read_text()
    assert rtl.index(str(helper)) < rtl.index(str(top))
    iface=project/"tb/env/dut_if.sv"
    original=iface.read_text()
    sva=(project/"tb/sva/dut_sva.sv").read_text()
    assert "clocking drv_cb @(negedge clk_b)" in original
    assert "clocking mon_cb @(negedge clk_b)" in original
    assert "@(negedge clk_b) disable iff (!rst_n)" in sva
    assert "@(posedge clk_b)" not in sva
    assert "parameter W = 13" in (project/"tb/env/dut_if.sv").read_text()

    # Whole real TB static compile using generated filelists, including SVA.
    from pyslang.driver import Driver
    cwd=Path.cwd()
    try:
        os.chdir(project/"sim")
        d=Driver();d.addStandardArgs()
        assert d.parseCommandLine("slang --top tb_top --timescale 1ns/1ps -DUT_ENABLE_SVA -f ../rtl/rtl.f -f ../tb/tb.f")
        assert d.processOptions() and d.parseAllSources()
        c=d.createCompilation();d.reportCompilation(c,False)
        assert d.reportDiagnostics(False)
        assert [x.name for x in c.getRoot().topInstances]==["tb_top"]
        records.append(dict(name="actual_formal_tb_static_l0",passed=True,result="pyslang whole TB static elaboration"))
    finally:os.chdir(cwd)

    if args.studio:
        studio=args.studio.resolve()
        assert json.loads(run(studio,"--project-ir",project,name="studio_ir_equality").stdout)==doc
        run(studio,"--self-test",project,name="studio_real_window")

    # By construction this second generation consumes the existing declaration,
    # verifies fingerprints, and must retain parameter and selected edge.
    regen=root/"regenerate"
    clone=json.loads(run(cli,"project-ir","generate",project/"svut.project.json",regen,name="generate_from_ir").stdout)
    assert clone["project_id"]==doc["project_id"]
    assert (regen/"tb/env/dut_if.sv").read_bytes()==iface.read_bytes()
    # Canonical S13 generation adds a real companion include. Verify it was
    # regenerated exactly too; don't silently drop it from the timed harness.
    scenario_companion=iface.parent/"dut_scenario.svh"
    event_companion=iface.parent/"dut_scenario_events.svh"
    has_scenario='`include "dut_scenario.svh"' in original
    has_events=False
    if has_scenario:
        assert scenario_companion.is_file()
        assert (regen/"tb/env/dut_scenario.svh").read_bytes()==scenario_companion.read_bytes()
        has_events='`include "dut_scenario_events.svh"' in scenario_companion.read_text()
        if has_events:
            assert event_companion.is_file()
            assert (regen/"tb/env/dut_scenario_events.svh").read_bytes()==event_companion.read_bytes()

    bad=root/"invalid destination"
    run(cli,"project-ir","create",flist,bad,"-m","edge_dut","--clk","result",success=False,name="reject_output_as_clock")
    assert not bad.exists()
    badlist=root/"cycle.f";badlist.write_text("-f cycle.f\n")
    run(cli,"project-ir","create",badlist,bad,"-m","edge_dut",success=False,name="reject_recursive_filelist")
    assert not bad.exists()
    run(cli,"project-ir","create",flist,bad,"-m","absent",success=False,name="reject_missing_top")
    assert not bad.exists()

    if args.verilator:
        # Avoid spaces in Verilator's host make directory. The interface copy is
        # byte-exact from the production generated file, not handwritten.
        with tempfile.TemporaryDirectory(prefix="svut-e06-edge-") as st:
            work=Path(st)
            production=[(iface,"dut_if.sv"),(helper,"helper.sv"),(top,"top.sv")]
            if has_scenario:
                production.append((scenario_companion,"dut_scenario.svh"))
            if has_events:
                production.append((event_companion,"dut_scenario_events.svh"))
            for src,name in production:
                shutil.copyfile(src,work/name)
                assert (work/name).read_bytes()==src.read_bytes()
            (work/"defs").mkdir()
            shutil.copyfile(header,work/"defs.svh")
            shutil.copyfile(local_header,work/"defs/local.svh")
            bench=work/"edge_test.sv"
            bench.write_text("""module edge_test;
timeunit 1ns;timeprecision 1ps;
logic clk_b=0;
always #5 clk_b=~clk_b;
dut_if #(.W(13)) vif(clk_b);
edge_dut #(.W(13)) dut(.clk_a(vif.clk_a),.clk_b(clk_b),.rst_n(vif.rst_n),
.valid_i(vif.valid_i),.a(vif.a),.b(vif.b),.valid_o(vif.valid_o),.result(vif.result));
initial begin
 #1;
 vif.rst_n=1;
 @(vif.drv_cb);
 if($time != 10) $fatal(1,"driver sampled wrong edge %0t",$time);
 vif.drv_cb.ut_drive_epoch <= vif.ut_epoch;
 vif.drv_cb.ut_valid_slot <= 1;
 vif.drv_cb.valid_i <= 1;
 vif.drv_cb.a <= 13'd3;
 vif.drv_cb.b <= 13'd4;
 #1;
 if(vif.a!=3 || vif.b!=4 || !vif.valid_i) $fatal(1,"drive did not reach DUT");
 @(vif.mon_cb);
 if($time != 20) $fatal(1,"monitor sampled wrong edge %0t",$time);
 @(vif.mon_cb);
 if($time != 30 || !vif.mon_cb.valid_o || vif.mon_cb.result!=7)
    $fatal(1,"monitor actual DUT sample mismatch t=%0t value=%0d",$time,vif.mon_cb.result);
 $display("E06 REAL NEGEDGE DRIVE/MONITOR PASS t=%0t result=%0d",$time,vif.mon_cb.result);
 $finish;
end
initial begin #100;$fatal(1,"timed out");end
endmodule
""")
            def build_and_run(obj,positive):
                run(args.verilator.resolve(),"--binary","--timing","--assert","-Wno-fatal","-CFLAGS","-std=c++20","-j","1",
                    "--top-module","edge_test","--Mdir",obj,"dut_if.sv","helper.sv","top.sv","edge_test.sv",
                    cwd=work,timeout=240,name="edge_compile_"+obj)
                return run(work/obj/"Vedge_test",cwd=work,success=positive,name="edge_run_"+obj)
            passed=build_and_run("obj_good",True)
            assert "REAL NEGEDGE DRIVE/MONITOR PASS" in passed.stdout
            mutant=original.replace("clocking mon_cb @(negedge clk_b)","clocking mon_cb @(posedge clk_b)",1)
            assert mutant!=original
            (work/"dut_if.sv").write_text(mutant)
            failed=build_and_run("obj_mutant",False)
            assert "monitor sampled wrong edge" in failed.stdout+failed.stderr

    # The GUI probe operates on a real project generated in this test, not a
    # standalone widget with a manually supplied edge label.
    if args.timing_probe:
        request=json.loads(run(cli,"sync",regen).stdout)
        request["gui"]["instrs"]=[dict(name="EDGE",beats="1",lat="2 4",cond="valid_i")]
        editor=root/"timing-edit.json";editor.write_text(json.dumps(request))
        run(cli,"patch",regen,editor,"--apply",name="timing_configuration")
        screenshot=args.screenshot.resolve() if args.screenshot else root/"timing.png"
        run(args.timing_probe.resolve(),regen,screenshot,name="real_timing_mouse_probe")
        assert screenshot.is_file() and screenshot.stat().st_size>1024

    # Re-elaborating parameter values and widths updates compile identity
    # while preserving project and port identities.
    changed=json.loads((project/"svut.project.json").read_text())
    changed["parameter_sets"][0]["values"]["W"]="15"
    for p_ in changed["ports"]:
        if p_["name"] in ("a","b"):p_["width"]["bits"]=15
        if p_["name"]=="result":p_["width"]["bits"]=16
    param_file=root/"parameter15.json"
    # All owned files are referenced from the declaration file's directory.
    param_file=project/"parameter15.json"
    param_file.write_text(json.dumps(changed))
    param_project=root/"parameter15"
    altered=json.loads(run(cli,"project-ir","generate",param_file,param_project,name="parameter_identity_change").stdout)
    assert altered["project_id"]==doc["project_id"]
    assert altered["dut"]["compile_identity"]!=doc["dut"]["compile_identity"]
    assert [p["id"] for p in altered["ports"]]==[p["id"] for p in doc["ports"]]
    assert "parameter W = 15" in (param_project/"tb/env/dut_if.sv").read_text()
    # A transitive same-directory include is part of the actual fingerprint.
    before_header=local_header.read_bytes()
    local_header.write_text("`define E06_UNUSED_HEADER 2\n")
    run(cli,"project-ir","generate",project/"svut.project.json",bad,success=False,name="reject_transitive_header_drift")
    assert not bad.exists()
    local_header.write_bytes(before_header)

    # Independently reproduced macro-width case: a same-directory header
    # includes another header, whose numeric macro forms a constant range.
    # Test actual preprocessor + canonical generator, not a synthetic JSON
    # width field. Unknown/complex/out-of-bound expressions remain refused.
    macro_dir=root/"macro folder";macro_dir.mkdir()
    (macro_dir/"width.svh").write_text('`include "value.svh"\n')
    value_header=macro_dir/"value.svh"
    value_header.write_text("`define E06_SIZE 9\n")
    macro_source=macro_dir/"macro.sv"
    macro_source.write_text("""`include "width.svh"
module macro_dut(input logic clk_b,rst_n,valid_i,
    input logic [`E06_SIZE-1:0] data_i,
    output logic valid_o, output logic [`E06_SIZE+1:0] data_o);
    assign valid_o=valid_i;
    assign data_o=data_i;
endmodule
""")
    (macro_dir/"leaf.f").write_text("macro.sv\n")
    macro_list=root/"macro list.f";macro_list.write_text('-F "macro folder/leaf.f"\n')
    macro_project=root/"macro project"
    macro_args=("-m","macro_dut","--clk","clk_b","--edge","negedge","--rst","rst_n","--rst_pol","low")
    macro_doc=json.loads(run(cli,"project-ir","create",macro_list,macro_project,*macro_args,name="macro_constant_bounds").stdout)
    macro_ports={p["name"]:p["width"] for p in macro_doc["ports"]}
    assert (macro_ports["data_i"]["state"],macro_ports["data_i"]["bits"])==("RESOLVED",9)
    assert (macro_ports["data_o"]["state"],macro_ports["data_o"]["bits"])==("RESOLVED",11)
    macro_clone=root/"macro regenerated"
    run(cli,"project-ir","generate",macro_project/"svut.project.json",macro_clone,name="macro_generate_from_ir")
    assert (macro_clone/"tb/env/dut_if.sv").read_bytes()==(macro_project/"tb/env/dut_if.sv").read_bytes()
    value_header.write_text("`define E06_SIZE 10\n")
    run(cli,"project-ir","generate",macro_project/"svut.project.json",bad,success=False,name="macro_header_drift")
    assert not bad.exists()
    for label,value in (("unknown","UNDECLARED"),("complex","9*2"),("out_of_bound","1000000000")):
        value_header.write_text(f"`define E06_SIZE {value}\n")
        result=run(cli,"project-ir","create",macro_list,bad,*macro_args,success=False,name="reject_macro_"+label)
        assert "/ports/" in result.stderr and "/width" in result.stderr and "unresolved or unsupported width" in result.stderr
        assert not bad.exists()

    # The old single-source filelist is a frozen byte contract, including
    # its historical unquoted +incdir+ line. The canonical IR path instead
    # must preserve spaces in a separately located real include directory.
    explicit_include=root/"分离 头文件中文";explicit_include.mkdir()
    config_header=explicit_include/"cfg.svh"
    config_header.write_text("`define E06_EXPLICIT_WIDTH 8\n")
    explicit_source=root/"explicit RTL source";explicit_source.mkdir()
    explicit_rtl=explicit_source/"top.sv"
    explicit_rtl.write_text("""`include "cfg.svh"
module explicit_dut(input logic clk_b,rst_n,valid_i,
    input logic [`E06_EXPLICIT_WIDTH-1:0] a,
    output logic valid_o,output logic [`E06_EXPLICIT_WIDTH-1:0] result);
    assign result=a;
    assign valid_o=valid_i;
endmodule
""")
    (explicit_source/"nested.f").write_text("top.sv\n")
    explicit_list=root/"explicit root.f"
    explicit_list.write_text(f'+incdir+"{explicit_include}"\n-F "explicit RTL source/nested.f"\n')
    explicit_project=root/"explicit canonical"
    explicit_doc=json.loads(run(cli,"project-ir","create",explicit_list,explicit_project,"-m","explicit_dut",
        "--clk","clk_b","--edge","negedge","--rst","rst_n","--rst_pol","low",name="canonical_spaced_include").stdout)
    assert str(config_header) in {s["path"] for s in explicit_doc["sources"] if s.get("kind")=="header"}
    quoted=f'+incdir+"{explicit_include}"'
    assert quoted in (explicit_project/"rtl/rtl.f").read_text().splitlines()
    try:
        os.chdir(explicit_project/"sim")
        d=Driver();d.addStandardArgs()
        assert d.parseCommandLine("slang --top tb_top --timescale 1ns/1ps -DUT_ENABLE_SVA -f ../rtl/rtl.f -f ../tb/tb.f")
        assert d.processOptions() and d.parseAllSources()
        c=d.createCompilation();d.reportCompilation(c,False)
        assert d.reportDiagnostics(False)
        assert [x.name for x in c.getRoot().topInstances]==["tb_top"]
        records.append(dict(name="canonical_spaced_include_static_l0",passed=True,result="pyslang real separate include directory"))
    finally:os.chdir(cwd)
    legacy_project=root/"legacy include contract"
    run(cli,"-f",explicit_rtl,"-I",explicit_include,"-m","explicit_dut","-o",legacy_project,name="legacy_spaced_include_contract")
    legacy_lines=(legacy_project/"rtl/rtl.f").read_text().splitlines()
    assert f'+incdir+{explicit_include}' in legacy_lines,legacy_lines
    assert quoted not in legacy_lines,legacy_lines

    # The declared external input checksum blocks replay after source mutation.
    helper.write_text(helper.read_text()+"\n// changed RTL\n")
    run(cli,"project-ir","generate",project/"svut.project.json",bad,success=False,name="reject_external_rtl_drift")
    assert not bad.exists()

if args.evidence:
    args.evidence.write_text(json.dumps(records,ensure_ascii=False,indent=2)+"\n")
print("E06 nested-filelist IR formal generation tests passed")
