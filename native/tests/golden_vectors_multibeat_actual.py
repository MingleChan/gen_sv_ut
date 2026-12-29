"""F08 actual canonical fixed multi-channel/multi-beat physical lifecycle.
The DUT has genuine two-cycle ADD tail and independent XOR response, explicit
physical OUT valid, actual mid-scene reset cancelling a pending ADD tail.
Expected data is authored independently from actual responses. Existing
Verilator class-event adaptation only; full production source real L0.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from p08_class import replace, rows

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('cli',type=Path);parser.add_argument('repo',type=Path);parser.add_argument('verilator',type=Path)
parser.add_argument('--evidence',type=Path,required=True)
a=parser.parse_args();cli=a.cli.resolve();repo=a.repo.resolve();verilator=a.verilator.resolve()
a.evidence.mkdir(parents=True,exist_ok=True);evidence=Path(tempfile.mkdtemp(prefix='multibeat-',dir=a.evidence.resolve()))
def put(p,s):p.write_text(s,encoding='utf-8')
def dump(p,j):put(p,json.dumps(j,indent=2)+'\n')
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def run(*argv,label,cwd=None,ok=True,timeout=120):
    argv=list(map(str,argv));print('F08 fixed multibeat',label,argv,flush=True)
    r=subprocess.run(argv,cwd=cwd,text=True,capture_output=True,timeout=timeout)
    put(evidence/(label+'.log'),'COMMAND: '+repr(argv)+'\nEXIT:'+str(r.returncode)+'\n'+r.stdout+'\n'+r.stderr)
    assert (r.returncode==0)==ok,(label,r.returncode,r.stdout[-6000:],r.stderr[-9000:])
    return r
with tempfile.TemporaryDirectory(prefix='f08-fixed-multi-')as td:
    root=Path(td);source=root/'qmulti.sv';project=root/'project'
    put(source,'''module qmulti(input logic clk,rst_n,in_valid,op_sel,
        input logic [7:0] data_i,output logic out_valid,
        output logic [7:0] result_o,output logic carry_o,reserved_o);
        logic delay0,delay1;logic [7:0] data0,data1;
        bit corrupt=0;
        initial corrupt=$test$plusargs("CORRUPT");
        always_ff @(posedge clk or negedge rst_n) begin
            if(!rst_n) begin delay0<=0;delay1<=0;data0<=0;data1<=0;end
            else begin
                delay0<=in_valid&&!op_sel;delay1<=delay0;
                data0<=data_i;data1<=data0;
            end
        end
        assign out_valid=rst_n&&(in_valid||delay1);
        assign result_o=in_valid?(op_sel?(data_i^8'h80):(data_i+8'd1)):
            delay1?(data1+8'd2+(corrupt?8'd1:8'd0)):0;
        assign carry_o=delay1?data1[0]:data_i[0];
        assign reserved_o=1'b0;
    endmodule
    ''')
    doc=json.loads(run(cli,'project-ir','create',source,project,'--clk','clk','--rst','rst_n','--edge','posedge','--rst_pol','low',label='generate').stdout)
    env=project/'tb/env';protocol=env/'dut_protocol.sv'
    replace(protocol,'tbl = \'{ \'{"default", 0, \'{0}} };','tbl = \'{ \'{"ADD", 1, \'{0,2}}, \'{"XOR", 1, \'{0}} };',1)
    replace(protocol,'return kind == "default" && beat.beat_valid;',
            'return beat.beat_valid && ((kind == "ADD" && !beat.op_sel) || (kind == "XOR" && beat.op_sel));',1)
    replace(protocol,'// USER_CODE_BEGIN: protocol0','// USER_CODE_BEGIN: protocol0\n`define QMULTI_SVUT_OUT_VALID out_valid',1)
    replace(protocol,'return auto_out_fire;','return auto_out_fire && (vif.mon_cb.out_valid === 1\'b1);',1)
    replace(env/'dut_scb.sv','// USER_CODE_BEGIN: required_fields','''// USER_CODE_BEGIN: required_fields
        require_output("ADD",0,"result_o");
        require_output("ADD",1,"result_o");
        require_output("ADD",1,"carry_o",'1,"odd");
        require_output("XOR",0,"result_o");
        require_output("XOR",0,"reserved_o",'1,"","reserved_spec");
        ''',1)
    replace(env/'dut_monitor.sv','// USER_CODE_BEGIN: output_conditions',
            '// USER_CODE_BEGIN: output_conditions\n        if(predicate=="odd") return head.data_i[0];',1)
    # Commit reviewed user code via the actual E06 transaction; never hand-edit digests.
    run(cli,'sync',project,'--save','--accept-disk',label='accept_reviewed_source')
    doc=json.loads((project/'svut.project.json').read_text())
    run(sys.executable,'-B',repo/'benchmarks/lint.py',cwd=project/'sim',label='actual_full_l0')
    snap={str(p.relative_to(project)):sha(p)for p in project.rglob('*')if p.is_file()}
    copy=root/'env';shutil.copytree(env,copy)
    replace(copy/'dut_monitor.sv','-> vif.mon_step_ev;','-> mon_step_ev;',1)
    for name in ['dut_if.sv','dut_scenario.svh','dut_scb.sv','dut_txn.sv','dut_protocol.sv']:
        assert (copy/name).read_bytes()==(env/name).read_bytes(),name
    harness=root/'bench.sv'
    put(harness,'''event mon_step_ev;
`include "dut_if.sv"
typedef virtual dut_if dut_vif_t;
`include "dut_logger.sv"
`include "dut_txn.sv"
`include "dut_protocol.sv"
`include "dut_scb.sv"
`include "dut_monitor.sv"
module f08_multibeat_bench;
    timeunit 1ns;timeprecision 1ps;
    bit clk=0;
    always #5 clk=~clk;
    dut_if pins(clk);
    qmulti dut(.clk(clk),.rst_n(pins.rst_n),.in_valid(pins.in_valid),.op_sel(pins.op_sel),
        .data_i(pins.data_i),.out_valid(pins.out_valid),.result_o(pins.result_o),
        .carry_o(pins.carry_o),.reserved_o(pins.reserved_o));
    dut_monitor mon;
    dut_scb scb;
    dut_logger logger;
    mailbox #(dut_txn) exp_box,act_box,cov_in,cov_out;
    always @(posedge clk) if(!pins.is_reset_active()) begin
        if(pins.in_valid)$display("[F08_MULTI_INPUT] OP=%0d DATA=%0d",pins.op_sel,pins.data_i);
        if(pins.out_valid)$display("[F08_MULTI_OUTPUT] DATA=%0d",pins.result_o);
    end
    initial begin
        bit pass,observer;
        exp_box=new();act_box=new();cov_in=new();cov_out=new();logger=new();
        dut_scb::begin_events();
        mon=new("mon",pins,act_box,cov_in,cov_out,logger);
        scb=new("scb",exp_box,act_box,logger);
        mon.connect_obligations(scb);scb.f08_require_mode();
        fork
            mon.monitor_main_loop();
            scb.collect_exp_loop();
            scb.collect_act_loop();
            // Same actual reset order as the generated environment; no
            // external golden participates and no synthetic event emitted.
            begin forever begin @(negedge pins.rst_n); mon.on_reset(); scb.on_reset(); end end
        join_none
        @(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
        pins.s13_run_plusargs();
        repeat(20) @(negedge clk);
        observer=mon.observer_ok();pass=scb.check_and_report();
        dut_scb::end_events();
        if(observer&&pass&&dut_scb::f08_mode())$display("[TB_TOP] OFFLINE_CAPTURE_COMPLETE");
        else $display("[TB_TOP] SIMULATION %s",observer&&pass?"PASS":"FAIL");
        $finish;
    end
    initial begin #100000ns;$fatal(1,"fixed multi watchdog");end
endmodule
''')
    obj=root/'obj'
    run(verilator,'--binary','--timing','-Wno-fatal','--timescale','1ns/1ps','-CFLAGS','-std=c++20','-j','1','--top-module','f08_multibeat_bench','--Mdir',obj,'-I'+str(copy),source,harness,cwd=root,label='real_multibeat_component_build',timeout=400)
    binary=obj/'Vf08_multibeat_bench'
    scene=root/'scene.stim';bundle=root/'bundle'
    def request(op,data):return f'active=1 pin.in_valid=1 pin.op_sel={op} pin.data_i={data}'
    authored=[('ADD',17,False),('XOR',52,False),('ADD',24,False),('ADD',33,True),('ADD',40,False)]
    put(scene,'\n'.join(['idle=1',request(0,17),'idle=3',request(1,52),'idle=2',
        request(0,24),'idle=3',request(0,33),'reset=1','idle=1',request(0,40),'idle=3'])+'\n')
    layout=json.loads(run(cli,'scenario',scene,'--project',project,'--seed','00042','-o',bundle,label='actual_scene').stdout)
    binding=json.loads(run(cli,'golden','binding',project,bundle,label='binding').stdout)
    ports={p['field']:p for p in binding.pop('ports')}
    def row(channel,epoch,seq,beat,field,value=None,waive=None):
        port=ports[field];return {'param_group':binding['parameter_set_id'],'channel':channel,'epoch':str(epoch),'input_seq':str(seq),
            'beat':str(beat),**port,'mask':'1'*port['width'],'state':'waived'if waive else 'required',
            'expected_bits':None if waive else format(value,f"0{port['width']}b"),'waiver_reason':waive}
    # Probe is deliberately wrong external key: use only actual ACCEPT from
    # the resulting real physical transcript, NEVER ACTUAL bits for golden.
    dummy=root/'probe.json';dump(dummy,dict(binding,rows=[row('ADD',0,0,0,'result_o',0)]))
    calibration=evidence/'actual_identity_probe.json'
    run(cli,'scenario','run',project,bundle,'--golden',dummy,'--audit',calibration,'--sim',binary,label='actual_identity_probe',ok=False)
    raw=Path(str(calibration)+'.f08.log').read_text()
    accepts=[r for r in rows(raw)if r['event']=='ACCEPT']
    assert [v['channel']for v in accepts]==[v[0]for v in authored],(accepts,raw[-9000:])
    assert len({v['epoch']for v in accepts})>=2,accepts
    golden_rows=[]
    for key,(channel,data,cancelled) in zip(accepts,authored):
        epoch,seq=key['epoch'],key['input_seq']
        if channel=='ADD':
            golden_rows.append(row(channel,epoch,seq,0,'result_o',data+1))
            if not cancelled:
                golden_rows.append(row(channel,epoch,seq,1,'result_o',data+2))
                if data&1:golden_rows.append(row(channel,epoch,seq,1,'carry_o',1))
        else:
            golden_rows.append(row(channel,epoch,seq,0,'result_o',data^0x80))
            golden_rows.append(row(channel,epoch,seq,0,'reserved_o',waive='reserved_spec'))
    golden_rows.reverse();golden=root/'golden.json';dump(golden,dict(binding,rows=golden_rows))
    def actual(name,sim=binary,vec=golden,ok=True):
        receipt=evidence/(name+'.json')
        run(cli,'scenario','run',project,bundle,'--golden',vec,'--audit',receipt,'--sim',sim,label=name,ok=ok)
        actual=json.loads(receipt.read_text());f08=actual['f08'];raw=Path(str(receipt)+'.f08.log')
        assert f08['raw_capture_sha256']==sha(raw) and f08['formal_signoff']is False
        assert actual['golden_match']==ok and not f08['judgment']['formal_pass'],actual
        return f08,raw.read_text()
    good,log=actual('actual_multichannel_multibeat')
    assert good['audit']=='COMPLETE' and good['physical_identity_verified'] and good['independent_floor_match'],good
    assert (good['physical_accepted'],good['physical_scheduled_beats'],good['physical_completed'],good['physical_cancelled'])==(5,9,8,1),good
    assert (good['required'],good['checked'],good['waived'],good['unreached'],good['cancelled'])==(9,9,1,2,2),good
    events=rows(log)
    acceptkeys={(r['channel'],r['epoch'],r['input_seq'])for r in events if r['event']=='ACCEPT'}
    scheduled={(r['channel'],r['epoch'],r['input_seq'],r['beat'])for r in events if r['event']=='EXPECT'and r['field']=='F08_SCHEDULED_BEAT'}
    completed={(r['channel'],r['epoch'],r['input_seq'],r['beat'])for r in events if r['event']=='COMPLETE'}
    cancelled={(r['channel'],r['epoch'],r['input_seq'],r['beat'])for r in events if r['event']=='CANCEL'and r['field']=='RESET'}
    assert len(acceptkeys)==5 and len(scheduled)==9 and len(completed)==8 and len(cancelled)==1
    assert completed.isdisjoint(cancelled) and scheduled==completed|cancelled
    assert next(iter(cancelled))==('ADD',accepts[3]['epoch'],accepts[3]['input_seq'],1)
    assert good['raw_audit']['verdict']=='INCOMPLETE' and all(rule['checked']==0 for rule in good['raw_audit']['obligations'])
    fault=root/'corrupt';put(fault,'#!'+sys.executable+'\nimport os,sys\np='+repr(str(binary))+'\nos.execv(p,[p,*sys.argv[1:],"+CORRUPT"])\n');fault.chmod(0o700)
    bad,_=actual('actual_corrupted_delayed_beat',fault,ok=False)
    assert bad['audit']=='FAIL' and bad['diff']==3 and bad['physical_identity_verified'],bad
    # Genuine simulator plus test-only corruption of one external sideband
    # output beat and corresponding golden. Raw independent EXPECT/COMPLETE
    # never changed; aggregate counts cannot hide the wrong beat.
    target=next(r for r in golden_rows if r['channel']=='ADD'and r['beat']=='1'and r['field']=='result_o')
    future=[dict(r,beat='99') if r==target else r for r in golden_rows]
    driftgold=root/'drift.json';dump(driftgold,dict(binding,rows=future))
    drift=root/'physical_beat_drift'
    testkey={k:target[k]for k in ['channel','epoch','input_seq','beat','field']}
    put(drift,'#!'+sys.executable+'\nimport json,subprocess,sys\np='+repr(str(binary))+'\nkey='+repr(testkey)+'\n'+'''child=subprocess.Popen([p,*sys.argv[1:]],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
for line in child.stdout:
    if line.startswith("[SVUT_F08_ROW_V1] "):
        record=json.loads(line.split(" ",1)[1])
        if all(record.get(k)==v for k,v in key.items()):
            record["beat"]="99";line="[SVUT_F08_ROW_V1] "+json.dumps(record,separators=(",",":"))+"\\n"
    sys.stdout.write(line);sys.stdout.flush()
sys.exit(child.wait())
''');drift.chmod(0o700)
    bad,_=actual('actual_wrong_beat_identity',drift,driftgold,False)
    assert bad['audit']=='INVALID' and bad['physical_identity_mismatch'] and not bad['physical_identity_verified'],bad
    assert all(sha(project/name)==digest for name,digest in snap.items())
print('F08 actual multi-channel/multi-beat fixed RTL/monitor/SCB, exact schedule/complete/reset, waived/unreached, actual corruption & external beat drift nonpass. Full L0 and actual limited class component; not commercial signoff.')
