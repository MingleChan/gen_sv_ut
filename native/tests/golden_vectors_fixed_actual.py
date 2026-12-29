"""F08 real fixed-latency canonical qadd + F07 authored MEMH oracle.
Full unmodified class TB (including permitted F06/RM user regions) L0, actual
generated interface/monitor/SCB and RTL via established Verilator class adapter.
No native commercial four-state signoff; one default channel / one output beat.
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
a.evidence.mkdir(parents=True,exist_ok=True);evidence=Path(tempfile.mkdtemp(prefix='fixed-',dir=a.evidence.resolve()))
def put(p,s):p.write_text(s,encoding='utf-8')
def dump(p,j):put(p,json.dumps(j,indent=2)+'\n')
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def run(*argv,label,cwd=None,ok=True,timeout=120):
    argv=list(map(str,argv));print('F08 fixed actual',label,argv,flush=True)
    r=subprocess.run(argv,cwd=cwd,text=True,capture_output=True,timeout=timeout)
    put(evidence/(label+'.log'),'COMMAND: '+repr(argv)+'\nEXIT:'+str(r.returncode)+'\n'+r.stdout+'\n'+r.stderr)
    assert (r.returncode==0)==ok,(label,r.returncode,r.stdout[-6000:],r.stderr[-9000:])
    return r
def fmt(w=8):return {'width':w,'fraction':2,'encoding':'twos-complement'}
def quant(w,loc):return {**fmt(w),'round':'RNE','overflow':'reject','truncate':loc}
with tempfile.TemporaryDirectory(prefix='f08-fixed-')as td:
    root=Path(td);source=root/'qadd.sv';project=root/'project'
    put(source,'''module qadd(input logic clk,rst_n,in_valid,
        input logic signed [7:0] a,b,perturb,
        output logic signed [7:0] dout,output logic out_valid);
        bit corrupt=0;
        initial corrupt=$test$plusargs("CORRUPT");
        assign dout=a+b+perturb+(corrupt?8'sd1:8'sd0);
        assign out_valid=in_valid;
    endmodule
    ''')
    doc=json.loads(run(cli,'project-ir','create',source,project,'--clk','clk','--rst','rst_n','--edge','posedge','--rst_pol','low',label='generate').stdout)
    env=project/'tb/env'
    assert doc['channels'][0]['mode']=='fixed_latency'
    # Explicit independently specified F06 output requirement, not a
    # condition or expected value generated from the external vector.
    replace(env/'dut_scb.sv','// USER_CODE_BEGIN: required_fields','// USER_CODE_BEGIN: required_fields\n        require_output("default",0,"dout");',1)
    rm=env/'dut_rm.sv';raw=rm.read_text();start=raw.index('// USER_CODE_BEGIN: rm0');end=raw.index('// USER_CODE_END: rm0',start)
    put(rm,raw[:start]+'''// USER_CODE_BEGIN: rm0
        exp_txn.dout = in_txn.a+in_txn.b+in_txn.perturb;
        exp_txn.check_dout = 1'b1;
        $display("[F08_FIXED_RM_EXECUTED]");
        '''+raw[end:])
    # Commit reviewed user code via the actual E06 transaction; never hand-edit digests.
    run(cli,'sync',project,'--save','--accept-disk',label='accept_reviewed_source')
    doc=json.loads((project/'svut.project.json').read_text())
    run(sys.executable,'-B',repo/'benchmarks/lint.py',cwd=project/'sim',label='actual_full_l0')
    snap={str(p.relative_to(project)):sha(p)for p in project.rglob('*')if p.is_file()}
    copy=root/'env';shutil.copytree(env,copy)
    replace(copy/'dut_monitor.sv','-> vif.mon_step_ev;','-> mon_step_ev;',1)
    replace(copy/'dut_rm.sv','@(vif.mon_step_ev)','@(mon_step_ev)',2)
    replace(copy/'dut_rm.sv','const ref dut_txn win','input dut_txn win',1)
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
`include "dut_rm.sv"
module f08_fixed_bench;
    timeunit 1ns;timeprecision 1ps;
    bit clk=0;
    always #5 clk=~clk;
    dut_if pins(clk);
    qadd dut(.clk(clk),.rst_n(pins.rst_n),.in_valid(pins.in_valid),
        .a(pins.a),.b(pins.b),.perturb(pins.perturb),.dout(pins.dout),.out_valid(pins.out_valid));
    dut_monitor mon;
    dut_scb scb;
    dut_rm_comb rm;
    dut_logger logger;
    mailbox #(dut_txn) in_box,exp_box,act_box,cov_in,cov_out;
    always @(posedge clk) if(!pins.is_reset_active()&&pins.in_valid)
        $display("[F08_FIXED_WIRE] A=%0d B=%0d P=%0d D=%0d",$signed(pins.a),$signed(pins.b),$signed(pins.perturb),$signed(pins.dout));
    initial begin
        bit pass,observer;
        in_box=new();exp_box=new();act_box=new();cov_in=new();cov_out=new();logger=new();
        dut_scb::begin_events();
        mon=new("mon",pins,act_box,cov_in,cov_out,logger);
        scb=new("scb",exp_box,act_box,logger);
        rm=new("rm");
        // Deliberate duplicate channel declaration, never a legitimate
        // multibeat schedule. F06 and original physical identity reject it.
        if ($test$plusargs("F08_COMPLEX")) begin
            string test_kinds[$];
            test_kinds=mon.kinds;
            test_kinds.push_back("default");
            mon.kinds=test_kinds;
        end
        mon.connect_obligations(scb);
        if(!dut_scb::f08_mode()) begin
            mon.add_rm_in_mbx(in_box);rm.bind_channels(pins,in_box,exp_box,logger);
        end else scb.f08_require_mode();
        fork
            mon.monitor_main_loop();
            scb.collect_exp_loop();
            scb.collect_act_loop();
            begin if(!dut_scb::f08_mode()) rm.run();end
        join_none
        @(negedge clk);pins.rst_n=1;pins.ut_drive_epoch=pins.ut_epoch;
        // Actual generated scenario decoder owns pins; no ordinary driver.
        pins.s13_run_plusargs();
        repeat(20) @(negedge clk);
        observer=mon.observer_ok();pass=scb.check_and_report();
        dut_scb::end_events();
        if(observer&&pass&&dut_scb::f08_mode())$display("[TB_TOP] OFFLINE_CAPTURE_COMPLETE");
        else $display("[TB_TOP] SIMULATION %s",observer&&pass?"PASS":"FAIL");
        $finish;
    end
    initial begin #100000ns;$fatal(1,"fixed watchdog");end
endmodule
''')
    obj=root/'obj'
    run(verilator,'--binary','--timing','-Wno-fatal','--timescale','1ns/1ps','-CFLAGS','-std=c++20','-j','1','--top-module','f08_fixed_bench','--Mdir',obj,'-I'+str(copy),source,harness,cwd=root,label='real_fixed_component_build',timeout=400)
    binary=obj/'Vf08_fixed_bench'
    scene=root/'scene.stim';bundle=root/'bundle'
    put(scene,'idle=1\nactive=1 pin.in_valid=1 pin.a=-3 pin.b=1 pin.perturb=1\nidle=1\nactive=1 pin.in_valid=1 pin.a=7 pin.b=2 pin.perturb=1\nidle=3\n')
    layout=json.loads(run(cli,'scenario',scene,'--project',project,'--seed','00042','-o',bundle,label='actual_scene').stdout)
    assert layout['handshake']['mode']=='fixed_latency'
    # Real calibration provides input IDs only; no actual output value is
    # copied to golden data.
    calibration=evidence/'identity_probe.json'
    probe=run(cli,'scenario','run',project,bundle,'--sim',binary,'--audit',calibration,label='actual_identity_probe')
    accepted=[r for r in rows(probe.stdout)if r['event']=='ACCEPT']
    assert len(accepted)==2,accepted
    assert '[F08_FIXED_RM_EXECUTED]' in probe.stdout
    ports={p['name']:p for p in doc['ports']}
    spec={'schema':'svut.fixed-point.v1','operands':[{'id':'lhs',**fmt()},{'id':'rhs',**fmt()}],
        'stages':[{'id':'sum','op':'add','lhs':'lhs','rhs':'rhs','sign_extension':'sign','intermediate':quant(12,'after_operation'),'result':quant(8,'after_intermediate')}],
        'output':'sum','on_unknown':'fail','on_divide_zero':'fail','tolerance':{'mode':'ulp','ulp':'1'}}
    specfile=root/'fixed.json';dump(specfile,spec)
    request={'schema':'svut.fixed-point.scene-input.v1','parameter_set_id':doc['dut']['parameter_set_id'],
        'channel_id':doc['channels'][0]['id'],'field':'dout','port_id':ports['dout']['id'],
        'operand_ports':{'lhs':ports['a']['id'],'rhs':ports['b']['id']},
        'rows':[{'channel':r['channel'],'epoch':str(r['epoch']),'input_seq':str(r['input_seq']),'beat':'0','scene_row':str(scene_row)}
            for r,scene_row in zip(accepted,[1,3])]}
    mapping=root/'mapping.json';dump(mapping,request)
    golden=root/'golden.json';put(golden,run(cli,'fixed-point','golden',project,bundle,specfile,mapping,label='F07_golden_from_verified_MEMH').stdout)
    data=json.loads(golden.read_text());assert [r['expected_bits']for r in data['rows']]==['11111110','00001001']
    def actual(name,sim=binary,ok=True):
        receipt=evidence/(name+'.json')
        run(cli,'scenario','run',project,bundle,'--golden',golden,'--audit',receipt,'--sim',sim,label=name,ok=ok)
        actual=json.loads(receipt.read_text());f08=actual['f08'];raw=Path(str(receipt)+'.f08.log')
        assert f08['raw_capture_sha256']==sha(raw) and f08['formal_signoff']is False
        assert actual['golden_match']==ok and not f08['judgment']['formal_pass']
        assert '[F08_FIXED_RM_EXECUTED]' not in raw.read_text()
        return f08,raw.read_text()
    good,log=actual('actual_fixed_tolerance_match')
    assert good['audit']=='COMPLETE' and good['physical_identity_verified'] and good['independent_floor_match']
    assert good['required']==good['checked']==2 and good['physical_accepted']==good['physical_completed']==2
    assert all(r['status']=='TOLERANCE_MATCH'for r in good['samples'])
    assert [r['actual_bits']for r in good['samples']]==['11111111','00001010']
    phases=[r for r in rows(log)if r['event']in ('ACCEPT','COMPLETE')]
    assert [r['event']for r in phases]==['ACCEPT','COMPLETE','ACCEPT','COMPLETE']
    for accept,complete in zip(phases[::2],phases[1::2]):
        assert (accept['epoch'],accept['input_seq'],accept['channel'])==(complete['epoch'],complete['input_seq'],complete['channel'])
        assert accept['beat']is None and complete['beat']==0
    assert good['raw_audit']['verdict']=='INCOMPLETE' and good['raw_audit']['obligations'][0]['checked']==0
    def wrapper(name,flag):
        path=root/name;put(path,'#!'+sys.executable+'\nimport os,sys\np='+repr(str(binary))+'\nos.execv(p,[p,*sys.argv[1:],'+repr(flag)+'])\n');path.chmod(0o700);return path
    fault,_=actual('actual_fixed_physical_two_ulp',wrapper('corrupt','+CORRUPT'),False)
    assert fault['audit']=='FAIL' and fault['diff']==2 and fault['physical_identity_verified']
    complex,_=actual('actual_fixed_duplicate_channel',wrapper('multibeat','+F08_COMPLEX'),False)
    assert complex['audit']!='COMPLETE'
    assert all(sha(project/name)==digest for name,digest in snap.items())
print('F07 actual verified MEMH signed oracle + F08 true fixed qadd monitor/SCB positive/physical fault and malformed duplicate channel nonpass; limited actual class component, full original L0 only')
