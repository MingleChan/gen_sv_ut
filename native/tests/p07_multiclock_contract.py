"""P07 generated multi-clock observation: real P08/F06, physical VCD oracle.

Test-first fixture. No generated event is authored by the Python harness; every
positive row comes from the generated sampler/emitter. Mutation tests deliberately
alter captured bytes only as negative integrity cases.
"""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[2]
RTL=ROOT/"native/tests/p07_dual_clock_dut.sv"
ELASTIC=dict(mode="ordered_untagged",request_valid="req_valid",request_ready="req_ready",
             response_valid="rsp_valid",response_ready="rsp_ready",request_payload=["req_data"],
             response_payload=["rsp_data"],capacity=4,wait_ready=64,wait_available=64,wait_consume=64)
CONFIG={"schema":"svut.multiclock.v1","precision_fs":"1000",
    "primary":{"clock":"clk","reset":"rst_n","edge":"posedge","polarity":"low",
               "period_fs":"10000000","phase_fs":"5000000","gate":["req_valid","req_ready"],"token":"req_data"},
    "observers":[{"clock":"aux_clk","reset":"aux_rst","edge":"negedge","polarity":"high",
                  "period_fs":"7500000","phase_fs":"1250000","gate":["aux_v"],"token":"aux_token",
                  "reset_windows_fs":[{"start":"0","end":"12000000"},{"start":"112000000","end":"123500000"}]},
                 {"clock":"coinc_clk","reset":"coinc_rst_n","edge":"posedge","polarity":"low",
                  "period_fs":"7500000","phase_fs":"2500000","gate":["coinc_v"],"token":"coinc_token",
                  "reset_windows_fs":[{"start":"0","end":"11250000"}]}],
    "links":[{"source":"clk","target":"aux_clk"},{"source":"clk","target":"coinc_clk"}]}
DOMAINS=[CONFIG["primary"],*CONFIG["observers"]]
ROW="[SVUT_EVENT_V2] "

def call(argv,cwd,ok=True,timeout=120):
    proc=subprocess.run([str(a) for a in argv],cwd=cwd,text=True,capture_output=True,timeout=timeout)
    if ok: assert proc.returncode==0,(argv,proc.returncode,proc.stdout[-4000:],proc.stderr[-6000:])
    else: assert proc.returncode>0,(argv,proc.returncode,proc.stdout[-4000:],proc.stderr[-6000:])
    return proc

def put(path,value):
    path.write_text(json.dumps(value,indent=2)+"\n",encoding="utf8")

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def snapshot(path):
    return {x.relative_to(path).as_posix():digest(x) for x in path.rglob("*") if x.is_file()}

def event_rows(log):
    return [json.loads(line.removeprefix(ROW)) for line in log.splitlines() if line.startswith(ROW)]

def configure(cli,work):
    ep=work/"elastic.json"; cp=work/"multiclock.json"
    put(ep,ELASTIC);put(cp,CONFIG)
    project=work/"project"
    command=[cli,"project-ir","create",RTL,project,"--clk","clk","--rst","rst_n",
             "--edge","posedge","--rst_pol","low","--elastic",ep,"--multiclock",cp]
    p=call(command,work)
    doc=json.loads(p.stdout); assert doc==json.loads((project/"svut.project.json").read_text())
    assert {r["name"] for r in doc["clock_domains"]}=={x["clock"] for x in DOMAINS}
    assert {r["name"] for r in doc["resets"]}=={x["reset"] for x in DOMAINS}
    # P08 independently owns the primary handshake, no auxiliary monitor
    # can introduce primary obligations or driver slots.
    ports={p["name"]:p["id"] for p in doc["ports"]}
    primary=next(x for x in doc["clock_domains"] if x["name"]=="clk")
    assert doc["channels"][0]["clock_id"]==primary["id"]
    assert len(doc["obligations"])==1 and doc["obligations"][0]["port_id"]==ports["rsp_data"]
    # Configuration validation must fail atomically, never create an
    # ambiguous physical owner or silently demote to single clock.
    variants=[
        ("precision",lambda c:c.update(precision_fs="250000")),
        ("fractional",lambda c:c["observers"][0].update(period_fs="7500001")),
        ("phase",lambda c:c["observers"][0].update(phase_fs="7500000")),
        ("wrong_primary",lambda c:c["primary"].update(clock="aux_clk")),
        ("clock_width",lambda c:c["observers"][0].update(clock="req_data")),
        ("clock_owner",lambda c:c["observers"][0].update(clock="req_valid")),
        ("wrong_reset",lambda c:c["observers"][0].update(reset="aux_v")),
        ("duplicate_domain",lambda c:c["observers"].append(copy.deepcopy(c["observers"][0]))),
        ("duplicate_gate",lambda c:c["primary"].update(gate=["req_valid","req_valid"])),
        ("gate_width",lambda c:c["observers"][0].update(gate=["aux_token"])),
        ("token_width",lambda c:c["observers"][0].update(token="aux_rst")),
        ("duplicate_link",lambda c:c["links"].append(copy.deepcopy(c["links"][0]))),
        ("self_link",lambda c:c["links"][0].update(target="clk")),
        ("missing_reset_window",lambda c:c["observers"][0].update(reset_windows_fs=[])),
        ("overlap_reset",lambda c:c["observers"][0]["reset_windows_fs"].append({"start":"120000000","end":"130000000"})),
        ("unaligned_reset",lambda c:c["observers"][0]["reset_windows_fs"][0].update(end="12000001")),
    ]
    before=snapshot(project)
    for name,change in variants:
        bad=copy.deepcopy(CONFIG);change(bad); file=work/(name+".json");put(file,bad)
        dest=work/("bad-"+name)
        call([cli,"project-ir","create",RTL,dest,"--clk","clk","--rst","rst_n",
              "--edge","posedge","--rst_pol","low","--elastic",ep,"--multiclock",file],work,False)
        assert not dest.exists() and snapshot(project)==before,name
    regenerated=work/"regenerated"
    call([cli,"project-ir","generate",project/"svut.project.json",regenerated],work)
    dd=json.loads((regenerated/"svut.project.json").read_text())
    assert dd["clock_domains"]==doc["clock_domains"] and dd["resets"]==doc["resets"]
    assert dd["obligations"]==doc["obligations"]
    assert (regenerated/"tb/tb_top.sv").read_bytes()==(project/"tb/tb_top.sv").read_bytes()

    # Actual reviewed source transaction: phase change produces real managed
    # top diff. Rejection/stale digest changes no project byte; preserving RM
    # customization is mandatory.
    rm=project/"tb/env/dut_rm.sv"
    raw=rm.read_text();marker="// USER_CODE_BEGIN: rm0"
    assert raw.count(marker)==1
    rm.write_text(raw.replace(marker,marker+"\n        // P07 protected user model\n"
                             "        exp_txn.rsp_data=in_txn.req_data ^ 8'h55;\n"
                             "        exp_txn.check_rsp_data=1'b1;"),encoding="utf8")
    modified=copy.deepcopy(CONFIG);modified["observers"][0]["phase_fs"]="3750000"
    modified_file=work/"phase_edit.json";put(modified_file,modified)
    before=snapshot(project)
    review=json.loads(call([cli,"project-ir","multiclock",project,modified_file],work).stdout)
    assert snapshot(project)==before and len(review["review_digest"])==64
    call([cli,"project-ir","multiclock",project,cp,"--accept",review["review_digest"]],work,False)
    assert snapshot(project)==before
    call([cli,"project-ir","multiclock",project,modified_file,"--accept",review["review_digest"]],work)
    assert "P07 protected user model" in rm.read_text()
    assert digest(project/"tb/tb_top.sv")!=before["tb/tb_top.sv"]
    changed=json.loads((project/"svut.project.json").read_text())
    assert changed["obligations"]==doc["obligations"]
    review2=json.loads(call([cli,"project-ir","multiclock",project,cp],work).stdout)
    call([cli,"project-ir","multiclock",project,cp,"--accept",review2["review_digest"]],work)
    assert (project/"tb/tb_top.sv").read_bytes()==(regenerated/"tb/tb_top.sv").read_bytes()
    assert "P07 protected user model" in rm.read_text()
    print("P07 declared IR, physical ownership, regeneration, reviewed phase edit and negative gates: PASS",flush=True)
    return project

def vcd_frames(path,scope="TOP.tb_top.u_dut"):
    """Actual VCD physical output: no event stream or generated metadata input.

    Coalesce all changes at one timestamp. Snapshot old values before changes:
    the fixture's gate/token are real stable physical signals or NBA outputs.
    """
    names={}; widths={}; scopes=[]; values={}; changes={}; when=None; unit=None
    timescale=False; header=True; rows=[]
    factors={"s":10**15,"ms":10**12,"us":10**9,"ns":10**6,"ps":1000,"fs":1}
    def flush():
        if when is None:return
        old=values.copy();values.update(changes)
        rows.append((when*unit,old,values.copy()))
        changes.clear()
    for raw in path.read_text(encoding="ascii").splitlines():
        line=raw.strip()
        if not line: continue
        if header:
            if line.startswith("$timescale"):
                timescale=True; scale=line.removeprefix("$timescale").strip()
            elif timescale: scale+=" "+line
            if timescale and "$end" in scale:
                match=re.fullmatch(r"\s*(\d+)\s*(s|ms|us|ns|ps|fs)\s*\$end",scale)
                assert match,(path,scale)
                unit=int(match[1])*factors[match[2]];timescale=False
            elif line.startswith("$scope"):
                scopes.append(line.split()[2])
            elif line.startswith("$upscope"):
                scopes.pop()
            elif line.startswith("$var"):
                parts=line.split(); width=int(parts[2]);code=parts[3];name=parts[4]
                names[".".join(scopes+[name])]=code
                widths[code]=width
            elif line.startswith("$enddefinitions"):
                header=False; assert unit
            continue
        if line.startswith("#"):
            flush();when=int(line[1:]);continue
        if line.startswith("$"):continue
        if line[0] in "01xzXZ":
            assert line[1:] in widths,(path,line)
            changes[line[1:]]=line[0].lower()
        elif line[0] in "bB":
            bits,code=line[1:].split();bits=bits.lower()
            assert code in widths and len(bits)<=widths[code]
            changes[code]=bits.rjust(widths[code],bits[0] if bits[0] in "xz" else "0")
    flush()
    assert rows and names
    # Some simulators name the root TOP; resolve only a unique actual DUT
    # scope, never a suffix matching different DUT instances.
    signals={d[key] for d in DOMAINS for key in ("clock","reset","token")}
    signals.update(g for d in DOMAINS for g in d["gate"])
    candidates={x.rsplit(".",1)[0] for x in names if x.endswith(".req_valid")}
    candidates=[x for x in candidates if x.endswith(".u_dut") and all(x+"."+s in names for s in signals)]
    assert len(candidates)==1,(scope,candidates,names)
    codes={s:names[candidates[0]+"."+s] for s in signals}
    return [(t,{s:old.get(k,"x") for s,k in codes.items()},{s:new.get(k,"x") for s,k in codes.items()})
            for t,old,new in rows]

def physical_samples(frames,domains=DOMAINS):
    """Independent local tick and reset generations from physical ledgers."""
    observations=[];resets=[];edges={d["clock"]:[] for d in domains}
    for d in domains:
        active="0" if d["polarity"]=="low" else "1"
        transition=("0","1") if d["edge"]=="posedge" else ("1","0")
        epoch=1;tick=0; last_reset=None
        for t,old,new in frames:
            clk,rst,token=d["clock"],d["reset"],d["token"]
            # Physical edge reads the VCD state immediately before any
            # NBA updates at this time. The production primary reset task
            # may release with NBA on a clock edge; it is still active for
            # that sample. Secondary reset windows are between sample edges.
            if (old[clk],new[clk])==transition:
                edges[clk].append(t)
                if old[rst]==("1" if active=="0" else "0"):
                    tick+=1
                    if all(old[g]=="1" for g in d["gate"]):
                        observations.append((clk,token,t,epoch,tick,old[token]))
            if last_reset!=new[rst]:
                if last_reset is not None and new[rst]==active: epoch+=1
                if new[rst]==active:tick=0
                resets.append((clk,rst,t,epoch,tick,new[rst]))
                last_reset=new[rst]
        times=edges[d["clock"]]
        assert len(times)>4
        assert times[0]==int(d["phase_fs"]),(d,times[:5])
        assert all(b-a==int(d["period_fs"]) for a,b in zip(times,times[1:])),(d,times)
    return sorted(observations),sorted(resets),edges

def actual_generated(args,work,project):
    # Full pristine production static elaboration, then a narrow accepted
    # virtual-interface adapter in a test-only duplicate. The actual P07
    # clock generation/observer and DUT physical wiring are copied verbatim
    # from the generated top, not reconstructed from Python's expected times.
    lint=call([sys.executable,ROOT/"benchmarks/lint.py"],project/"sim")
    assert "0 errors" in (lint.stdout+lint.stderr).lower() or "build succeeded" in (lint.stdout+lint.stderr).lower()
    physical=project/"tb/tb_top.sv";top=physical.read_text()
    # Actual full generated top remains the source, not rebuilt from a
    # Python-provided clock or observer. Only the class dispatch/import are
    # narrowly adapted for the accepted Verilator virtual-interface subset.
    for marker in ("clocks","observers","start","finish"):
        assert top.count("// SVUT_P07_BEGIN: "+marker)==1,(marker,top)
        assert top.count("// SVUT_P07_END: "+marker)==1,(marker,top)
    env=project/"tb/env"
    from p08_class import replace
    replace(env/"dut_monitor.sv","-> vif.mon_step_ev;","-> mon_step_ev;",1)
    replace(env/"dut_rm.sv","@(vif.mon_step_ev)","@(mon_step_ev)",2)
    replace(env/"dut_rm.sv","const ref dut_txn win","input dut_txn win",1)
    replace(env/"dut_driver.sv","            #0;","            #1ps;",1)
    # Keep canonical project/source hashes valid for inspect/audit; only the
    # compiler test copy receives tool-specific adaptions.
    # Caller restores these exact source bytes before interpreting evidence.
    bench=work/"p07_class.sv"
    preamble="""
event mon_step_ev;
`include "dut_if.sv"
typedef virtual dut_if dut_vif_t;
`include "dut_logger.sv"
`include "dut_txn.sv"
`include "dut_protocol.sv"
`include "dut_scb.sv"
`include "dut_monitor.sv"
`include "dut_rm.sv"
`include "dut_driver.sv"
"""
    directed="""
    dut_monitor mon;dut_scb scb;dut_rm_comb rm;dut_driver drv;dut_logger logger;
    mailbox #(dut_txn) in_box,exp_box,act_box,drv_box,cov_in,cov_out;
    task automatic submit(logic [7:0] value);
        dut_txn item;longint unsigned returned;
        item=new();item.req_data=value;dut_protocol::apply_ctrl_defaults(item);
        returned=drv.p08_returned_cnt;drv_box.put(item);
        for(int n=0;drv.p08_returned_cnt==returned;n++) begin
            if(n>=32)$fatal(1,"P07 actual driver did not return");
            @(negedge clk);
        end
    endtask
    task automatic p07_test(output bit pass_flag);
        $dumpfile("physical.vcd");$dumpvars(0,tb_top.u_dut);
        logger=new();in_box=new();exp_box=new();act_box=new();drv_box=new(1);cov_in=new();cov_out=new();
        mon=new("mon",dut_if_inst,act_box,cov_in,cov_out,logger);
        scb=new("scb",exp_box,act_box,logger);rm=new("rm");drv=new("drv",dut_if_inst,drv_box,logger);
        mon.connect_obligations(scb);mon.add_rm_in_mbx(in_box);rm.bind_channels(dut_if_inst,in_box,exp_box,logger);
        fork mon.monitor_main_loop();scb.collect_exp_loop();scb.collect_act_loop();rm.run();join_none
        dut_if_inst.wait_reset_release();@(negedge clk);
        dut_if_inst.ut_drive_epoch=dut_if_inst.ut_epoch;
        fork drv.run();join_none
        submit(8'h11);
        repeat(2) @(negedge clk);submit(8'h22);
        repeat(3) @(negedge clk);submit(8'h33);
        repeat(3) @(negedge clk);submit($test$plusargs("REPEAT_SOURCE")?8'h33:8'h44);
        repeat(12) @(negedge clk);#1ps;
        void'(mon.p08_check_driver_count(drv.p08_accepted_cnt));
        pass_flag=mon.observer_ok()&&scb.check_and_report();
        $display("P07_PHYSICAL_COUNTS DRIVER=%0d IN=%0d OUT=%0d",drv.p08_accepted_cnt,cov_in.num(),cov_out.num());
    endtask
"""
    assert top.count("    import dut_pkg::*;")==1
    replaced=top.replace("    import dut_pkg::*;","")
    dispatch="dut_test_mgr::run_test(dut_if_inst, pass_flag);"
    assert replaced.count(dispatch)==1
    replaced=replaced.replace(dispatch,"p07_test(pass_flag);")
    assert replaced.count("endmodule : tb_top")==1
    bench.write_text(preamble+replaced.replace("endmodule : tb_top",directed+"\nendmodule : tb_top"),encoding="utf8")
    # Use actual generated additional pure observer modules, if separate.
    generated=project/"tb/observation/svut_multiclock.sv"
    assert generated.is_file(),generated
    cmd=[args.verilator,"--binary","--timing","--trace","-Wno-fatal","--timescale","1ns/1ps",
         "-CFLAGS","-std=c++20","-j","1","--top-module","tb_top","--Mdir",work/"obj",
         "-I"+str(env),RTL,generated,bench]
    build=call(cmd,work,timeout=360)
    (work/"build.log").write_text(build.stdout+"\n"+build.stderr)
    return work/"obj/Vtb_top"

def inspect(cli,project,log,work,ok=True,expected_sha=None):
    args=[cli,"multiclock","inspect",project,log]
    if expected_sha:args+=["--expect-sha",expected_sha]
    p=call(args,work,ok)
    return json.loads(p.stdout) if ok else p

def fourstate(args,work,project):
    assert args.iverilog and args.vvp,"P07 actual four-state procedural probe requires real Icarus/vvp"
    model=project/"tb/observation/svut_multiclock.sv"
    exe=work/"fourstate.vvp"
    call([args.iverilog,"-g2012","-D","SVUT_P07_PROCEDURAL_PROBE","-s","p07_fourstate_dut",
          "-o",exe,model,ROOT/"native/tests/p07_fourstate_dut.sv"],work)
    proc=call([args.vvp,exe],work); (work/"fourstate.log").write_text(proc.stdout)
    rows=[r for r in proc.stdout.splitlines() if r.startswith(("R ","S ","END "))]
    expected=["R 0 1 0 0","R 2000000 1 0 1","S 5000000 1 1 1 11 10100101",
              "S 15000000 1 2 1 11 xz000101","S 25000000 1 3 2 1x 01010101",
              "S 35000000 1 4 2 z0 00000000","R 42000000 2 0 0","R 50000000 2 0 1",
              "S 55000000 2 1 1 11 00111100","END 3 4 5 3 0"]
    assert rows==expected,(rows,expected)
    print("P07 generated pure Icarus four-state procedural capability probe PASS; not clocking #1step or CDC signoff",flush=True)

def check_actual(args,work,project,exe):
    evidence={}
    for name,flags in [("normal",[]),("duplicate_target",["+DUP_TARGET"]),
                       ("duplicate_source",["+REPEAT_SOURCE"]),("missing_target",["+DROP_TARGET"]),
                       ("primary_mutation",["+CORRUPT_PRIMARY"])]:
        scenario=work/name;scenario.mkdir()
        proc=subprocess.run([str(exe),"+SVUT_EVENT_RUN=p07-physical","+SVUT_EVENT_TASK="+name,*flags],
                            cwd=scenario,text=True,capture_output=True,timeout=60)
        assert (proc.returncode==0)==(name!="primary_mutation"),(name,proc.returncode,proc.stdout[-8000:],proc.stderr[-3000:])
        log=scenario/"runtime.log";log.write_text(proc.stdout)
        wave=scenario/"physical.vcd";assert wave.stat().st_size>0
        actual=event_rows(proc.stdout)
        assert [r["event_seq"] for r in actual]==list(range(1,len(actual)+1))
        assert all(r["run_id"]=="p07-physical" and r["task_id"]==name for r in actual)
        expected,resets,edges=physical_samples(vcd_frames(wave))
        p07=[r for r in actual if r["channel"]=="p07"]
        rows=[r for r in p07 if r["event"]=="SAMPLE" and r["field"].startswith("token:")]
        observed=sorted((r["domain"],r["field"].split(":",1)[1],int(r["sim_time_fs"]),r["epoch"],r["tick"],r["actual"]) for r in rows)
        assert observed==expected,(name,observed,expected)
        rrows=[r for r in p07 if r["event"]=="SAMPLE" and r["field"].startswith("reset:")]
        actual_reset=sorted((r["domain"],r["field"].split(":",1)[1],int(r["sim_time_fs"]),r["epoch"],r["tick"],r["actual"]) for r in rrows)
        assert actual_reset==resets,(name,actual_reset,resets)
        assert all(r["sample_region"]=="p07_clocking_1step" and r["width"]==8 and r["input_seq"] is None and r["beat"] is None for r in rows)
        assert all(r["sample_region"]=="p07_reset_transition" and r["width"]==1 for r in rrows)
        assert {r["epoch"] for r in rows if r["domain"]=="clk"}=={1}
        assert len({r["epoch"] for r in rows if r["domain"]=="aux_clk"})>=2 or name=="missing_target"
        assert set(edges["clk"])&set(edges["coinc_clk"]),edges
        # Main independent accepted/completed/checked obligations exact even
        # when passive observation is duplicate, missing or reset-boundary.
        audit=json.loads(call([args.svut,"audit",log,"--json","--project",project,"--execution","SUCCESS","--qualification","LIMITED"],
                              scenario,name!="primary_mutation").stdout)
        assert audit["elastic"]["accepted"]==4 and audit["elastic"]["completed"]==4,audit
        assert len(audit["obligations"])==1 and audit["obligations"][0]["required"]==4,audit
        assert audit["obligations"][0]["checked"]==4 and not audit["judgment"]["formal_pass"],audit
        assert (audit["obligations"][0]["diff"]>0)==(name=="primary_mutation")
        report=inspect(args.svut,project,log,scenario,True,digest(log))
        assert report["schema"]=="svut.multiclock.report.v1" and report["cdc_signoff"] is False
        assert report["raw_sha256"]==digest(log) and report["run_id"]=="p07-physical" and report["task_id"]==name
        assert report["complete"] is True,report
        by={r["event_seq"]:r for r in actual}; declared={(d["source"],d["target"]) for d in CONFIG["links"]}
        links=report["links"]
        # Oracle derives association from independent actual physical ledgers;
        # no guessed match by sample sequence, local tick or timestamp.
        # Any reset change partitions both domains, including same-time reset.
        expected_links=set()
        for source,target in declared:
            # Initial assertions are captured but not treated as a pre-existing
            # segment. Every later reset assertion or release breaks context.
            breaks=sorted({t for clk,rst,t,ep,tick,val in resets if clk in (source,target)})
            def segment(t):return sum(x<=t for x in breaks)
            left=[r for r in rows if r["domain"]==source]
            right=[r for r in rows if r["domain"]==target]
            for l in left:
                if set(l["actual"])-set("01") or int(l["sim_time_fs"]) in breaks:continue
                ll=[x for x in left if x["actual"]==l["actual"] and int(x["sim_time_fs"]) not in breaks and segment(int(x["sim_time_fs"]))==segment(int(l["sim_time_fs"]))]
                rr=[x for x in right if x["actual"]==l["actual"] and int(x["sim_time_fs"]) not in breaks and segment(int(x["sim_time_fs"]))==segment(int(l["sim_time_fs"]))]
                if len(ll)==len(rr)==1 and int(l["sim_time_fs"])<int(rr[0]["sim_time_fs"]):
                    expected_links.add((l["event_seq"],rr[0]["event_seq"],l["actual"]))
        assert {(l["source_event_seq"],l["target_event_seq"],l["token"]) for l in links}==expected_links,(name,report,expected_links)
        assert all(int(by[l["source_event_seq"]]["sim_time_fs"])<int(by[l["target_event_seq"]]["sim_time_fs"]) for l in links)
        if name=="normal":
            assert links and any(by[l["target_event_seq"]]["domain"]=="aux_clk" for l in links),report
            same=[(a,b) for a in rows for b in rows if a["domain"]=="clk" and b["domain"]=="coinc_clk" and a["sim_time_fs"]==b["sim_time_fs"] and a["actual"]==b["actual"]]
            assert same and all((a["event_seq"],b["event_seq"],a["actual"]) not in expected_links for a,b in same),(same,rows)
            # A specific unique same-time pair: absence of a link must be
            # noncausal, not accidentally explained by a duplicate target.
            unique_same=[(a,b) for a,b in same if
                sum(r["domain"]=="clk" and r["actual"]==a["actual"] for r in rows)==1 and
                sum(r["domain"]=="coinc_clk" and r["actual"]==b["actual"] for r in rows)==1]
            assert unique_same,(same,rows)
            for a,b in unique_same:
                assert all(any(u["event_seq"]==r["event_seq"] and u["reason"]=="NONCAUSAL_OR_SAME_TIME"
                               for u in report["unlinked"]) for r in (a,b)),(a,b,report)
            assert any(r["domain"]=="aux_clk" and r["epoch"]==2 for r in rows)
        if name=="missing_target":assert not any(by[l["target_event_seq"]]["domain"]=="aux_clk" for l in links)
        evidence[name]={"raw_sha256":digest(log),"wave_sha256":digest(wave),"audit":audit,"report":report,
                        "actual_physical_samples":observed,"actual_reset_transitions":actual_reset}
        print("P07 physical",name,len(observed),"samples",len(links),"unique links; primary independently checked 4",flush=True)
    normal=work/"normal/runtime.log"
    original=normal.read_text()
    # Integrity failures are mutations of real captured evidence, not
    # synthetic positive simulator records.
    actual_marker=next(line for line in original.splitlines() if line.startswith("[SVUT_P07_BEGIN_V1]"))
    attacks={"missing_domain_end":"\n".join(x for x in original.splitlines() if not (x.startswith("[SVUT_P07_END_V1]") and "DOMAIN=aux_clk" in x))+"\n",
             "wrong_raw_sha":original+"# altered captured bytes\n",
             "indented_reserved_marker":original+"\n  \t"+actual_marker+"\n",
             "malformed_reserved_marker":original+"\n"+actual_marker.replace("[SVUT_P07_BEGIN_V1]","[SVUT_P07?BEGIN_V1]",1)+"\n"}
    for label,log in attacks.items():
        file=work/(label+".log");file.write_text(log)
        inspect(args.svut,project,file,work,False,digest(normal) if label=="wrong_raw_sha" else None)
    # Missing one actual secondary SAMPLE, renumber E03 correctly and repair
    # trailer. Mandatory independent per-domain receipt must catch it.
    lines=original.splitlines(); index=next(i for i,s in enumerate(lines) if s.startswith(ROW) and '"domain":"aux_clk"' in s and '"field":"token:aux_token"' in s)
    del lines[index];ordinal=0
    for i,line in enumerate(lines):
        if line.startswith(ROW):
            value=json.loads(line.removeprefix(ROW));ordinal+=1;value["event_seq"]=ordinal
            lines[i]=ROW+json.dumps(value,separators=(",",":"))
        elif line.startswith("[SVUT_EVENTS_END_V2]"):lines[i]=f"[SVUT_EVENTS_END_V2] COUNT={ordinal}"
    missing=work/"missing_sample.log";missing.write_text("\n".join(lines)+"\n")
    inspect(args.svut,project,missing,work,False)
    # Negative mutation derived from an actually captured stream. A real
    # four-state procedural probe above established X/Z fidelity; here
    # inject uncertain token/gate evidence into existing physical rows to
    # ensure the host never claims another same-segment link as unique.
    rs=event_rows(original);report=evidence["normal"]["report"]
    target_links=[l for l in report["links"] if next(r for r in rs if r["event_seq"]==l["target_event_seq"])["domain"]=="aux_clk"]
    assert target_links
    selected=target_links[0]
    by={r["event_seq"]:r for r in rs}
    source_row=by[selected["source_event_seq"]]
    boundary=sorted({int(r["sim_time_fs"]) for r in rs if r["channel"]=="p07" and
                     r["domain"] in ("clk","aux_clk") and r["field"].startswith("reset:")})
    def segment(t):return sum(x<=int(t) for x in set(boundary))
    altered=[]
    for line in original.splitlines():
        if line.startswith(ROW):
            v=json.loads(line.removeprefix(ROW))
            if v["event_seq"]==source_row["event_seq"]:
                v["actual"]="xz"+v["actual"][2:];line=ROW+json.dumps(v,separators=(",",":"))
        elif line.startswith("[SVUT_P07_END_V1] DOMAIN=clk "):
            line=re.sub(r" UNKNOWN=(\d+)",lambda m:" UNKNOWN="+str(int(m[1])+1),line,count=1)
        altered.append(line)
    uncertain=work/"unknown-token-negative.log";uncertain.write_text("\n".join(altered)+"\n")
    negative=inspect(args.svut,project,uncertain,work)
    assert any(u["reason"]=="UNKNOWN_TOKEN" and u["event_seq"]==source_row["event_seq"] for u in negative["unlinked"])
    assert all(by[l["target_event_seq"]]["domain"]!="aux_clk" or
        segment(by[l["source_event_seq"]]["sim_time_fs"])!=segment(source_row["sim_time_fs"]) for l in negative["links"]),negative
    # Even all P07 sidebands erased cannot become qualified project-bound
    # observation or an E01 formal PASS; primary field proof remains exact.
    no_p07=[];ordinal=0
    for line in original.splitlines():
        if line.startswith("[SVUT_P07_"):continue
        if line.startswith(ROW):
            value=json.loads(line.removeprefix(ROW))
            if value["channel"]=="p07":continue
            ordinal+=1;value["event_seq"]=ordinal
            line=ROW+json.dumps(value,separators=(",",":"))
        elif line.startswith("[SVUT_EVENTS_END_V2]"):line=f"[SVUT_EVENTS_END_V2] COUNT={ordinal}"
        no_p07.append(line)
    absent=work/"all_p07_removed.log";absent.write_text("\n".join(no_p07)+"\n")
    inspect(args.svut,project,absent,work,False)
    r=subprocess.run([str(args.svut),"audit",str(absent),"--json","--project",str(project),"--execution","SUCCESS","--qualification","FULL"],
                     cwd=work,text=True,capture_output=True,timeout=60)
    assert r.returncode>=0,(r.returncode,r.stderr)
    audited=json.loads(r.stdout)
    assert not audited["judgment"]["formal_pass"],audited
    assert audited["obligations"][0]["required"]==audited["obligations"][0]["checked"]==4,audited
    # Identity-only change: same physical names, same periods/phases, but
    # a different actual observer edge. Original raw time stamps alone do
    # not establish the declared edge, so old PLAN must refuse it.
    root_before=(project/"tb/tb_top.sv").read_bytes()
    changed=copy.deepcopy(CONFIG);changed["observers"][0]["edge"]="posedge"
    edge_edit=work/"edge_only_edit.json";put(edge_edit,changed)
    review=json.loads(call([args.svut,"project-ir","multiclock",project,edge_edit],work).stdout)
    call([args.svut,"project-ir","multiclock",project,edge_edit,"--accept",review["review_digest"]],work)
    assert (project/"tb/tb_top.sv").read_bytes()!=root_before
    stale=inspect(args.svut,project,normal,work,False,digest(normal))
    assert "identity mismatch" in stale.stderr,stale.stderr
    restore=work/"restore_original_domains.json";put(restore,CONFIG)
    review=json.loads(call([args.svut,"project-ir","multiclock",project,restore],work).stdout)
    call([args.svut,"project-ir","multiclock",project,restore,"--accept",review["review_digest"]],work)
    assert (project/"tb/tb_top.sv").read_bytes()==root_before
    assert inspect(args.svut,project,normal,work,True,digest(normal))["plan_sha256"]==evidence["normal"]["report"]["plan_sha256"]
    put(work/"evidence.json",evidence)

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("svut",type=Path);ap.add_argument("--verilator",type=Path)
    ap.add_argument("--iverilog",type=Path);ap.add_argument("--vvp",type=Path)
    ap.add_argument("--work",type=Path);ap.add_argument("--contract-only",action="store_true")
    args=ap.parse_args();args.svut=args.svut.resolve()
    temp=tempfile.TemporaryDirectory(prefix="p07-actual-") if not args.work else None
    if args.work:
        base=args.work.resolve();base.mkdir(parents=True,exist_ok=True)
        work=Path(tempfile.mkdtemp(prefix="run-",dir=base))
    else:work=Path(temp.name)
    print("P07 evidence directory:",work,flush=True)
    project=configure(args.svut,work)
    if args.contract_only:return
    assert args.verilator,"Actual P07 backend required; --contract-only is not dynamic acceptance"
    args.verilator=args.verilator.resolve()
    fourstate(args,work,project)
    env=project/"tb/env"
    preserved={p:p.read_bytes() for p in (env/"dut_monitor.sv",env/"dut_rm.sv",env/"dut_driver.sv")}
    try:exe=actual_generated(args,work,project)
    finally:
        for p,data in preserved.items():p.write_bytes(data)
    check_actual(args,work,project,exe)
    if args.work:
        # Only a successful current physical run publishes this pointer; raw
        # evidence directories are never removed or overwritten.
        pointer=base/"latest-success.json"
        staged=base/(work.name+".pointer.tmp")
        put(staged,{"work":str(work),"cli_sha256":digest(args.svut)})
        staged.replace(pointer)
if __name__=="__main__":main()
