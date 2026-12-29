"""F10 contract, actual generated concurrent assertions and separate four-state L1 probe.

This script is added before the implementation. Compile and run an actual small
SVA module for supported simulator capabilities, NOT the full formal class TB.
The four-state Icarus probe uses the same generated predicates but must never be
advertised as concurrent SVA execution or formal signoff.
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
KINDS = ["RV_VALID_HOLD", "DATA_STABLE", "CTRL_KNOWN", "DATA_KNOWN",
         "RESET_CONTROL", "RESET_RELEASE", "RESPONSE_BOUND", "NO_SPURIOUS_RESPONSE",
         "FIFO_LEVEL_RANGE"]
RTL = """module contract_dut(
  input logic clk,rst_n,
  input logic req_v, rsp_r,
  input logic [7:0] req_data,
  output logic req_r, rsp_v,
  output logic [7:0] rsp_data,
  output logic [2:0] level,
  output logic marker
);
  assign req_r=1; assign rsp_v=req_v; assign rsp_data=req_data; assign level=0; assign marker=1;
endmodule
"""
ELASTIC = dict(mode="ordered_untagged",request_valid="req_v",request_ready="req_r",
    response_valid="rsp_v",response_ready="rsp_r",request_payload=["req_data"],
    response_payload=["rsp_data"],capacity=4,wait_ready=2,wait_available=3,wait_consume=8)
CONFIG = {"schema":"svut.sva.v1","rules":[
    {"kind":k,"enabled":True,**({
        "RESET_CONTROL":{"port":"marker","value":1},
        "RESET_RELEASE":{"port":"marker","value":1},
        "FIFO_LEVEL_RANGE":{"port":"level","min":0,"max":4},
        "RESPONSE_BOUND":{"max_cycles":2}
    }.get(k,{}))}
    for k in KINDS
]}

def run(args, cwd, ok=True, timeout=90):
    p=subprocess.run([str(a) for a in args],cwd=cwd,text=True,
                     capture_output=True,timeout=timeout)
    assert (p.returncode==0)==ok,(args,p.returncode,p.stdout[-5000:],p.stderr[-5000:])
    return p

def put(path, data):
    path.write_text(json.dumps(data,indent=2)+"\n",encoding="utf8")

def tree(path):
    return {p.relative_to(path).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in path.rglob("*") if p.is_file()}

def config_contract(cli,work):
    src=work/"contract_dut.sv";src.write_text(RTL)
    ep=work/"elastic.json";put(ep,ELASTIC)
    cp=work/"assertions.json";put(cp,CONFIG)
    on=work/"on"; args=[cli,"project-ir","create",src,on,"--elastic",ep]
    run(args+["--assertions",cp],work)
    d=json.loads((on/"svut.project.json").read_text())
    assert {r["kind"] for r in d["assertions"] if r.get("managed_rule")=="F10"}==set(KINDS)
    assert any(r["kind"]=="output_known" for r in d["assertions"])
    assert all(r["enabled"] for r in d["assertions"] if r.get("managed_rule")=="F10")
    sva=(on/"tb/sva/dut_sva.sv").read_text()
    assert "USER_CODE_BEGIN: assertions" in sva and "a_no_xz_rsp_data" in sva
    assert "dut_sva_bind u_dut_sva_bind();" in (on/"tb/tb_top.sv").read_text()
    for k in KINDS: assert k in sva, k
    # Re-generation with an intact F10 definition must regenerate and rebind
    # managed assertion source IDs, not reject explicit typed declarations.
    regenerated=work/"regenerated"
    run([cli,"project-ir","generate",on/"svut.project.json",regenerated],work)
    regenerated_doc=json.loads((regenerated/"svut.project.json").read_text())
    assert {r["kind"] for r in regenerated_doc["assertions"] if r.get("managed_rule")=="F10"}==set(KINDS)
    for path in ["tb/sva/dut_sva.sv","tb/env/dut_pkg.sv","tb/tb_top.sv"]:
        assert (regenerated/path).read_bytes()==(on/path).read_bytes(),path
    # No-rule default and all disabled must render exactly the same old
    # bytes, including the original optional UT_ENABLE_SVA behavior.
    defaults=work/"default"; disabled=work/"all_disabled"
    run([cli,"project-ir","create",src,defaults,"--elastic",ep],work)
    cfg=copy.deepcopy(CONFIG)
    for r in cfg["rules"]: r["enabled"]=False
    put(cp,cfg);run([cli,"project-ir","create",src,disabled,"--elastic",ep,"--assertions",cp],work)
    for path in ["tb/sva/dut_sva.sv","tb/env/dut_pkg.sv","tb/tb_top.sv"]:
        assert (defaults/path).read_bytes()==(disabled/path).read_bytes(),path
    for i,k in enumerate(KINDS):
        off=copy.deepcopy(CONFIG);off["rules"][i]["enabled"]=False
        put(cp,off)
        dest=work/(k+"_off")
        run([cli,"project-ir","create",src,dest,"--elastic",ep,"--assertions",cp],work)
        dd=json.loads((dest/"svut.project.json").read_text())
        row=next(r for r in dd["assertions"] if r.get("managed_rule")=="F10" and r["kind"]==k)
        assert row["enabled"] is False
        code=(dest/"tb/sva/dut_sva.sv").read_text()
        # Actual property action with its rule ID must be absent when disabled.
        assert not re.search(r'(?:report_sva_error|svut_f10_report_once)\(\s*"'+k+r'"',code)
    for bad in [
        {"kind":"UNKNOWN_RULE","enabled":True},
        {"kind":"FIFO_LEVEL_RANGE","enabled":True,"port":"level","min":4,"max":1},
        {"kind":"RESET_CONTROL","enabled":True,"port":"marker","value":2},
        {"kind":"RESET_RELEASE","enabled":True,"port":"missing","value":1},
        {"kind":"RESPONSE_BOUND","enabled":True,"max_cycles":999999999}
    ]:
        put(cp,{"schema":"svut.sva.v1","rules":[bad]})
        dest=work/"bad"
        run([cli,"project-ir","create",src,dest,"--elastic",ep,"--assertions",cp],work,False)
        assert not dest.exists()
    # Actual declarative preview/apply: preserve user assertion body, and do
    # not write on preview, stale fingerprint, or rejected out-of-region edit.
    user_sva=on/"tb/sva/dut_sva.sv"
    original=user_sva.read_text()
    user_sva.write_text(original.replace("// USER_CODE_BEGIN: assertions",
         "// USER_CODE_BEGIN: assertions\n    // F10 protected customization"),encoding="utf8")
    off=copy.deepcopy(CONFIG);off["rules"][0]["enabled"]=False
    put(cp,off); before=tree(on)
    review=json.loads(run([cli,"project-ir","assertions",on,cp],work).stdout)
    assert tree(on)==before
    put(cp,CONFIG)
    run([cli,"project-ir","assertions",on,cp,"--accept",review["review_digest"]],work,False)
    assert tree(on)==before
    put(cp,off)
    run([cli,"project-ir","assertions",on,cp,"--accept",review["review_digest"]],work)
    assert "F10 protected customization" in user_sva.read_text()
    d2=json.loads(run([cli,"project-ir","inspect",on],work).stdout)
    assert any(r.get("managed_rule")=="F10" and r["kind"]=="RV_VALID_HOLD" and not r["enabled"] for r in d2["assertions"])
    preserved=user_sva.read_text()
    user_sva.write_text(preserved.replace("module dut_sva","module modified_dut_sva",1))
    before=tree(on)
    run([cli,"project-ir","assertions",on,cp],work,False)
    assert tree(on)==before
    user_sva.write_text(preserved)
    # A fresh configured project for actual rule execution.
    put(cp,CONFIG)
    active=work/"active"
    run([cli,"project-ir","create",src,active,"--elastic",ep,"--assertions",cp],work)
    print("F10 typed IR/disable/validation/project preview/apply protected regions: PASS")
    return active
def package_stub(active, destination):
    raw=(active/"tb/env/dut_pkg.sv").read_text()
    lo=raw.index("    // Shared SVA Error Counter")
    hi=raw.index("    // 4. DPI-C",lo)
    # Only virtual-interface/class wrapper removed. Actual generated SVA
    # package globals, error/reporting/stub counters are reused verbatim.
    destination.write_text("package dut_pkg;\n"+raw[lo:hi]+"""
    class dut_scb;
       static function bit masked_sample(string name); return 0; endfunction
    endclass
endpackage
""")


def raw_trace(tagged=False, l1=False):
    tags="""
    logic [7:0] req_epoch=0,req_seq=0,rsp_epoch=0,rsp_seq=0;
    logic flush=0,kill=0;
    logic [7:0] kill_epoch=0,kill_seq=0;
""" if tagged else ""
    tag_pins=""",.req_epoch(req_epoch),.req_seq(req_seq),
        .rsp_epoch(rsp_epoch),.rsp_seq(rsp_seq),.flush(flush),.kill(kill),
        .kill_epoch(kill_epoch),.kill_seq(kill_seq)""" if tagged else ""
    tag_cases="""
        if (scenario=="tag_kill") begin
            // Pending held response canceled before response sampling; new
            // request and response with a different tag share this edge.
            req_v=1; req_r=1; req_seq=1; rsp_v=1; rsp_r=0; rsp_seq=1; tick();
            req_v=1; req_seq=2; rsp_seq=2; kill=1; kill_seq=1;
            rsp_r=1; tick(); kill=0; req_v=0; rsp_v=0; tick();
        end else if(scenario=="tag_flush") begin
            req_v=1; req_r=1; req_seq=3; rsp_v=0; tick();
            req_v=1; req_seq=4; rsp_v=1; rsp_seq=4; rsp_r=1; flush=1;
            tick(); flush=0; req_v=0; rsp_v=0; tick();
        end else if(scenario=="tag_stale") begin
            req_v=1; req_r=1; req_seq=1; rsp_v=0; tick();
            req_v=0; kill=1; kill_seq=1; rsp_v=1; rsp_r=1; rsp_seq=1; tick();
        end
""" if tagged else ""
    return """
module f10_top;
    timeunit 1ns; timeprecision 1ps;
""" + ("" if l1 else "    import dut_pkg::*;\n")+"""
    logic clk=0,rst_n=0;
    logic req_v=0,req_r=1,rsp_v=0,rsp_r=1;
    logic [7:0] req_data=8'h11,rsp_data=8'h22;
    logic [2:0] level=0;
    logic marker=1;
    string scenario;
"""+tags+"""
    dut_sva dut_check(.clk(clk),.rst_n(rst_n),.req_v(req_v),.req_r(req_r),
        .rsp_v(rsp_v),.rsp_r(rsp_r),.req_data(req_data),.rsp_data(rsp_data),
        .level(level),.marker(marker)"""+tag_pins+""");
    always #5 clk=~clk;
    task automatic tick();
        @(posedge clk); @(negedge clk);
    endtask
    initial begin
        if (!$value$plusargs("CASE=%s",scenario)) scenario="healthy";
        // Assert reset value deliberately NONZERO. A separate release check
        // applies only on the first sampled active edge, not during all data.
        if(scenario=="RESET_CONTROL") marker=0;
        tick(); marker=1; rst_n=1;
        if(scenario=="RESET_RELEASE") marker=0;
        tick(); marker=1;
        if(scenario=="CTRL_KNOWN") begin req_v=1'bx; tick(); req_v=0; end
        if(scenario=="CTRL_UNKNOWN_VALID") begin rsp_v=1'bz; tick(); rsp_v=0; end
        if(scenario=="DATA_KNOWN") begin req_v=1; req_r=0; req_data=8'hxz; tick();
            req_data=8'h11; end
        if(scenario=="DATA_KNOWN_RESPONSE") begin
            req_v=1; req_r=1; rsp_v=1; rsp_r=1; rsp_data=8'hxz; tick();
            req_v=0; rsp_v=0; rsp_data=8'h22; tick();
        end
        if(scenario=="FIFO_LEVEL_RANGE") begin level=5; tick(); level=0; end
        if(scenario=="NO_SPURIOUS_RESPONSE") begin rsp_v=1; rsp_r=1; tick(); rsp_v=0; end
        if(scenario=="RESPONSE_BOUND") begin req_v=1; req_r=1; tick();
            req_v=0; repeat(4) tick(); rst_n=0; tick(); rst_n=1; tick(); end
        // After a reset the active sample shows no failures from canceled
        // pending trackers. Healthy always exercises all enabled properties.
        if(scenario=="reset_pending") begin
            req_v=1; req_r=1; rsp_v=0; tick();
            req_v=0; rst_n=0; tick(); rst_n=1; repeat(4) tick();
        end
        if(scenario=="idle_unknown") begin req_data=8'hxx; rsp_data=8'hzz;
            req_v=0; rsp_v=0; tick(); req_data=8'h11; rsp_data=8'h22; end
        if(scenario!="vacuous") begin
            req_v=1; req_r=0; rsp_v=0; rsp_r=0; tick();
            if(scenario=="RV_VALID_HOLD") req_v=0;
            if(scenario=="DATA_STABLE") req_data=8'h33;
            // Equal edge accept + available (legal latency zero).
            req_r=1; rsp_v=req_v; rsp_r=0; tick();
            req_v=0;
            if(scenario=="RV_VALID_HOLD_RESPONSE") rsp_v=0;
            if(scenario=="DATA_STABLE_RESPONSE") rsp_data=8'h44;
            tick();
            // Once available, downstream stall is not response-latency
            // timeout. Hold for > RESPONSE_BOUND while the data stays stable.
            repeat(4) tick(); rsp_r=1; tick();
            rsp_v=0; tick();
        end
"""+tag_cases+("""
        $display("F10_L1_PROCEDURAL_END"); $finish;
""" if l1 else """
        if (svut_f10_finish() && g_sva_err_cnt==0) begin
            $display("F10_CONCURRENT_PASS"); $finish;
        end else begin
            $display("F10_CONCURRENT_REJECT COUNT=%0d",g_sva_err_cnt);
            // SVA action receipts are independently reflected in E01 even
            // where a contradictory old success log is subsequently appended.
            $finish;
        end
""")+"""
    end
endmodule
"""


def full_static(active):
    p=run([sys.executable,ROOT/"benchmarks/lint.py"],active/"sim",timeout=100)
    assert "0 errors" in (p.stdout+p.stderr).lower() or "build succeeded" in (p.stdout+p.stderr).lower(), (p.stdout,p.stderr)
    return (p.stdout+p.stderr)[-4000:]


def compile_actual(verilator, active, folder, tagged=False):
    folder.mkdir()
    package_stub(active,folder/"pkg.sv")
    shutil.copy2(active/"tb/sva/dut_sva.sv",folder/"sva.sv")
    (folder/"top.sv").write_text(raw_trace(tagged))
    p=run([verilator,"--binary","--timing","--assert","-Wno-fatal","--timescale","1ns/1ps",
           "-CFLAGS","-std=c++20","-j","1","--top-module","f10_top",
           "--Mdir",folder/"obj",folder/"pkg.sv",folder/"sva.sv",folder/"top.sv"],folder,timeout=360)
    return folder/"obj/Vf10_top", (p.stdout+p.stderr)[-2500:]


def l1_module(active):
    # Remove ONLY concurrent/property syntax and the full dut_pkg import.
    # Reuse exact declarations, state transitions and sampled predicates
    # from generated F10 SV. This checks true four-state L1 behavior, NOT SVA
    # execution, Reactive receipts, full TB, qualification or signoff.
    code=(active/"tb/sva/dut_sva.sv").read_text()
    code=code.replace("    import dut_pkg::*;\n","")
    begin=code.index("    // 1. Auto-Generated")
    end=code.index("    // F10: IR-owned")
    old=code[begin:end]
    monitors=[]
    # Retain original auto X/Z predicates as independent L1 checks too; parse
    # property text structurally, never turn a true/false expectation into code.
    for match in re.finditer(r"property p_no_xz_(\w+);\s*@(\([^\n]+\)) disable iff \(([^\n]+)\)\s*([^;]+);",old):
        port,tick,disable,expr=match.groups()
        monitors.append(f'    always @{tick} if (!({disable}) && (({expr}) !== 1\'b1)) $display("[L1_AUTO][{port}]");')
    assert len(monitors)>=3
    code=code[:begin]+code[end:]
    properties=re.compile(r"    // F10_RULE (\w+) (\w+)\n(    wire f10_p\d+_app = .*?;\n    wire (f10_p\d+_ok) = .*?;\n)    a_f10_p\d+: assert property .*?\n    end\n",re.S)
    seen=[]
    def replace(m):
        kind,label,wires,name=m.groups();seen.append(kind)
        return wires+f'    always @(posedge clk) if ({name} !== 1\'b1) $display("[L1_F10][{kind}] {label}");\n'
    code=properties.sub(replace,code)
    assert seen and "assert property" not in code[begin:code.index("USER_CODE_BEGIN: assertions")]
    # The following user section comments are kept untouched.
    return code.replace("endmodule : dut_sva","\n".join(monitors)+"\nendmodule : dut_sva")


def run_l1(iverilog,vvp,active,folder,cases,tagged=False):
    folder.mkdir()
    (folder/"sva.sv").write_text(l1_module(active))
    (folder/"top.sv").write_text(raw_trace(tagged,True))
    exe=folder/"probe"
    run([iverilog,"-g2012","-s","f10_top","-o",exe,folder/"sva.sv",folder/"top.sv"],folder,timeout=100)
    results={}
    for case in cases:
        p=run([vvp,exe,f"+CASE={case}"],folder)
        assert "F10_L1_PROCEDURAL_END" in p.stdout
        results[case]=p.stdout
    return results


def assert_e01(cli,work,log_text,kind):
    log=work/"actual-sva-plus-contradictory-pass.log"
    # Synthetic independent successful field footer is intentionally appended;
    # the actual generated SVA trace preceding it MUST still rule out PASS.
    log.write_text(log_text+"\n[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0\n"
                   "[SVUT_FIELDS_END_V1] COUNT=1\n[TB_TOP] SIMULATION PASS  |  DUT: contract_dut  |  TIME: 100\n")
    result=run([cli,"audit",log,"--json","--execution","SUCCESS","--qualification","FULL"],work,False)
    d=json.loads(result.stdout)
    assert d["verdict"]=="FAIL" and not d["judgment"]["formal_pass"],d
    assert any(x["source"]=="SVA" and x["kind"]==kind for x in d["judgment"]["failure_sources"]),d
    return d


def runtime_contract(args,active,work):
    evidence={"static_pyslang":full_static(active),"actual_sva_two_state":{}, "procedural_four_state":{}, "disabled":{}}
    exe,bld=compile_actual(args.verilator,active,work/"actual")
    evidence["verilator_build"]=bld
    positive=run([exe,"+CASE=healthy"],work/"actual").stdout
    assert "F10_CONCURRENT_PASS" in positive and "STATE=UNREACHED" not in positive and "[SVA]" not in positive,positive
    for kind in KINDS: assert re.search(r"KIND="+kind+r".*STATE=EXERCISED",positive),positive
    evidence["actual_sva_two_state"]["healthy"]=positive
    # Use an ACTUAL generated concurrent receipt stream; independent positive
    # field proof here is synthetic, not falsely advertised as DUT signoff.
    # Receipts alone cannot create formal proof.
    positive_raw=work/"actual-sva-positive.log"
    positive_raw.write_text(positive+"\n[TB_TOP] SIMULATION PASS\n")
    unverified=json.loads(run([args.svut,"audit",positive_raw,"--json","--execution","SUCCESS","--qualification","FULL"],work,False).stdout)
    assert unverified["verdict"]=="UNVERIFIED" and not unverified["judgment"]["formal_pass"],unverified
    positive_raw.write_text(positive+"\n[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0\n"
                            "[SVUT_FIELDS_END_V1] COUNT=1\n[TB_TOP] SIMULATION PASS\n")
    audited=json.loads(run([args.svut,"audit",positive_raw,"--json","--execution","SUCCESS","--qualification","FULL"],work).stdout)
    assert audited["verdict"]=="COMPLETE" and not audited["judgment"]["formal_pass"] and audited["judgment"]["qualification"]=="LIMITED",audited
    assert audited["judgment"]["qualification_request"]=="FULL" and audited["judgment"]["status"]=="UNCHECKED",audited
    assert len(audited["sva_receipts"])==13 and all(r["state"]=="EXERCISED" for r in audited["sva_receipts"]),audited
    # Unbound default audit cannot self-certify FULL from two-state Verilator receipts alone.
    unbound=json.loads(run([args.svut,"audit",positive_raw,"--json"],work).stdout)
    assert unbound["verdict"]=="COMPLETE" and unbound["judgment"]["qualification"]=="LIMITED" and not unbound["judgment"]["formal_pass"],unbound
    import hashlib
    prov_forged=work/"forged.provenance.json"
    prov_forged.write_text(json.dumps({
        "schema":"svut.backend.provenance.v1",
        "backend":{"name":"verilator","version":"5.054","flags":["--binary","--timing","--assert","-Wno-fatal","-CFLAGS","-std=c++20","-j","1"]},
        "qualification":"FULL","smoke":False,"log_sha256":hashlib.sha256(positive_raw.read_bytes()).hexdigest()
    }))
    forged=json.loads(run([args.svut,"audit",positive_raw,"--json","--qualification","FULL","--provenance",prov_forged],work,False).stdout)
    assert forged["verdict"]=="INVALID" and not forged["judgment"]["formal_pass"],forged
    evidence["actual_sva_positive_receipts_audit"]=audited
    reset_pending=run([exe,"+CASE=reset_pending"],work/"actual").stdout
    assert "F10_CONCURRENT_PASS" in reset_pending and "[SVA]" not in reset_pending,reset_pending
    evidence["actual_sva_two_state"]["reset_pending"]=reset_pending
    known_negatives=set(KINDS)-{"CTRL_KNOWN","DATA_KNOWN"}
    for case in sorted(known_negatives|{"RV_VALID_HOLD_RESPONSE","DATA_STABLE_RESPONSE","vacuous"}):
        log=run([exe,f"+CASE={case}"],work/"actual").stdout
        kind=case.removesuffix("_RESPONSE") if case in {"RV_VALID_HOLD_RESPONSE","DATA_STABLE_RESPONSE"} else case
        if case=="vacuous": kind="F10_UNREACHED"
        assert f"[SVA][{kind}]" in log and "F10_CONCURRENT_REJECT" in log and "F10_CONCURRENT_PASS" not in log,(case,log)
        evidence["actual_sva_two_state"][case]={"log":log,"e01":assert_e01(args.svut,work,log,kind)}
    noassert=run([exe,"+CASE=healthy","+verilator+noassert"],work/"actual").stdout
    assert "STATE=NOT_EXECUTED" in noassert and "F10_CONCURRENT_REJECT" in noassert,noassert
    evidence["actual_sva_two_state"]["noassert"]={"log":noassert,"e01":assert_e01(args.svut,work,noassert,"F10_NOT_EXECUTED")}
    receipt_only="\n".join(line for line in noassert.splitlines() if not line.startswith("[SVA][F10_NOT_EXECUTED]"))
    alone=assert_e01(args.svut,work,receipt_only,"F10_NOT_EXECUTED")
    paired=evidence["actual_sva_two_state"]["noassert"]["e01"]
    for result in [alone,paired]:
        cause=next(x for x in result["judgment"]["failure_sources"] if x["source"]=="SVA" and x["kind"]=="F10_NOT_EXECUTED")
        assert cause["count"]==13,cause
    evidence["actual_sva_receipt_only_rejected"]=alone
    # Actual four-state execution of every predicate, independent from SVA
    # support. Both invalid beats and nonzero reset are real positive tests.
    cases=KINDS+["healthy","idle_unknown","CTRL_UNKNOWN_VALID","DATA_KNOWN_RESPONSE"]
    l1=run_l1(args.iverilog,args.vvp,active,work/"l1",cases)
    for case,log in l1.items():
        if case in {"healthy","idle_unknown"}: assert "[L1_F10]" not in log and "[L1_AUTO]" not in log,(case,log)
        else:
            kind={"CTRL_UNKNOWN_VALID":"CTRL_KNOWN","DATA_KNOWN_RESPONSE":"DATA_KNOWN"}.get(case,case)
            assert f"[L1_F10][{kind}]" in log,(case,log)
            if case=="DATA_KNOWN_RESPONSE": assert "[L1_AUTO][rsp_data]" in log,log
    evidence["procedural_four_state"]=l1
    # Switch semantics: the precise same mutated physical trace executes
    # on each independently generated single-disabled rule variant. The
    # disabled rule's procedural check and concurrent property are absent.
    for kind in KINDS:
        path=work/(kind+"_off")
        assert not re.search(r'(?:report_sva_error|svut_f10_report_once)\(\s*"'+kind+r'"',
                             (path/"tb/sva/dut_sva.sv").read_text())
        extra=["DATA_KNOWN_RESPONSE","idle_unknown"] if kind=="DATA_KNOWN" else []
        results=run_l1(args.iverilog,args.vvp,path,work/(kind+"_disabled_probe"),[kind,*extra])
        assert f"[L1_F10][{kind}]" not in results[kind],(kind,results[kind])
        if extra:
            # Turning off F10 DATA_KNOWN must not turn off the original
            # auto-output valid-X/Z assertion (qualified response payload).
            assert "[L1_AUTO][rsp_data]" in results["DATA_KNOWN_RESPONSE"]
            assert "[L1_F10][DATA_KNOWN]" not in results["DATA_KNOWN_RESPONSE"]
            assert "[L1_AUTO]" not in results["idle_unknown"]
        evidence["disabled"][kind]=results
    tagged=tagged_project(args.svut,work)
    evidence["static_pyslang_tagged"]=full_static(tagged)
    texe,_=compile_actual(args.verilator,tagged,work/"actual_tagged",True)
    for case in ["tag_kill","tag_flush","tag_stale","healthy"]:
        log=run([texe,f"+CASE={case}"],work/"actual_tagged").stdout
        if case=="tag_stale":
            assert "[SVA][NO_SPURIOUS_RESPONSE]" in log and "F10_CONCURRENT_REJECT" in log,log
        else:
            assert "F10_CONCURRENT_PASS" in log and "[SVA]" not in log,(case,log)
        evidence["actual_sva_two_state"][case]=log
    print("F10 real-generated SVA: full pyslang static; Verilator sampled actionable + tagged; Icarus real four-state procedural; E01 negative merge; per-rule switch: PASS")
    return evidence


def tagged_project(cli,work):
    src=work/"tagged_dut.sv"
    rtl=RTL.replace("output logic marker", """output logic marker,
    input logic [7:0] req_epoch,req_seq,kill_epoch,kill_seq,
    input logic flush,kill,
    output logic [7:0] rsp_epoch,rsp_seq""")
    rtl=rtl.replace("assign req_r=1;", "assign rsp_epoch=req_epoch; assign rsp_seq=req_seq; assign req_r=1;")
    src.write_text(rtl)
    mode={**ELASTIC,"mode":"ordered_tagged","request_epoch":"req_epoch","request_seq":"req_seq",
          "response_epoch":"rsp_epoch","response_seq":"rsp_seq",
          "flush":"flush","kill":"kill","kill_epoch":"kill_epoch","kill_seq":"kill_seq"}
    ep=work/"tagged_elastic.json"; cp=work/"tagged_assertions.json";put(ep,mode);put(cp,CONFIG)
    dest=work/"tagged"
    run([cli,"project-ir","create",src,dest,"--elastic",ep,"--assertions",cp],work)
    return dest

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("svut",type=Path)
    p.add_argument("--verilator",type=Path)
    p.add_argument("--iverilog",type=Path)
    p.add_argument("--vvp",type=Path)
    p.add_argument("--evidence",type=Path)
    args=p.parse_args()
    args.svut=args.svut.resolve()
    try:
        import resource
        resource.setrlimit(resource.RLIMIT_CORE,(0,0))
    except ImportError: pass
    with tempfile.TemporaryDirectory(prefix="f10-contract-") as tmp:
        work=Path(tmp); active=config_contract(args.svut.resolve(),work)
        if not all([args.verilator,args.iverilog,args.vvp]):
            print("F10 dynamic/static qualification: NOT RUN (simulator paths missing)")
            return
        evidence=runtime_contract(args,active,work)
        if args.evidence: put(args.evidence.resolve(),evidence)

if __name__=="__main__":
    main()
