"""Joint S13/P08: actual generated readmemh + real wire DUT + generated P08
monitor/SCB/event/F06, with the established Verilator two-state class-port
adaptation in a test copy. Complete class TB only gets separate L0 elaboration.
An external backend's replay receipt is never a formal UVS signoff.
"""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from p08_protocol import rtl, config
from p08_class import bench, replace, rows

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('cli',type=Path);parser.add_argument('repo',type=Path);parser.add_argument('verilator',type=Path)
parser.add_argument('--evidence',type=Path,required=True)
a=parser.parse_args();cli=a.cli.resolve();repo=a.repo.resolve();verilator=a.verilator.resolve()
evidence_root=a.evidence.resolve();evidence_root.mkdir(parents=True,exist_ok=True)
# CTest can rerun the same build tree (including a restored build cache).
# Keep all previous immutable audit receipts; each actual replay requires
# its own fresh output path and must never overwrite earlier evidence.
evidence=Path(tempfile.mkdtemp(prefix='run-',dir=evidence_root)).resolve()
print('S13 tagged evidence',evidence,flush=True)

def run(*args,cwd=None,ok=True,label,timeout=180):
    command=list(map(str,args));print('S13 tagged',label,*command,flush=True)
    result=subprocess.run(command,cwd=cwd,text=True,capture_output=True,timeout=timeout)
    (evidence/(label+'.log')).write_text('COMMAND: '+str(command)+'\nEXIT: '+str(result.returncode)+'\n'+result.stdout+'\n'+result.stderr,encoding='utf-8')
    assert (result.returncode==0)==ok,(label,command,result.returncode,result.stdout[-4000:],result.stderr[-4000:])
    return result

def put(path,text):path.write_text(text,encoding='utf-8')
def phy(log,kind):
    return [tuple(map(int,m))for m in re.findall(r'\[S13_WIRE_'+kind+r'\] E=(\d+) S=(\d+) D=(\d+)',log)]

with tempfile.TemporaryDirectory(prefix='s13-tagged-')as td:
    work=Path(td);src=work/'tagged.sv';decl=work/'tagged.json';project=work/'project'
    # Known physical READY stall on every offer: N=2 is an elapsed-tick
    # boundary, not a fixed number of guessed queue entries or transfer calls.
    source=rtl(True);assert source.count('int req_stall=0, latency=1;')==1
    put(src,source.replace('int req_stall=0, latency=1;','int req_stall=2, latency=1;'))
    declaration=config(True);declaration.update(wait_ready=2,wait_available=8,wait_consume=32)
    put(decl,json.dumps(declaration));doc=json.loads(run(cli,'project-ir','create',src,project,'--clk','clk','--rst','rst_n','--edge','posedge','--rst_pol','low','--elastic',decl,label='generate').stdout)
    env=project/'tb/env';generated=env/'dut_if.sv';decoder=env/'dut_scenario.svh'
    assert decoder.is_file() and '`include "dut_scenario.svh"'in generated.read_text()
    assert doc['channels'][0]['protocol']['mode']=='ordered_tagged'
    production_env=(env/'dut_env.sv').read_text();base=(project/'tb/tests/base_test.sv').read_text()
    assert 'if (!scenario_active) drv.run();'in production_env
    assert 'if (!scenario_active) begin' in production_env and 'mon.p08_check_driver_count(drv.p08_accepted_cnt)'in production_env
    assert 'if (env.scenario_active) vif.s13_run_plusargs();'in base
    # Static elaboration of unmodified, complete native TB. Separate from the
    # class subset dynamics below. Never conflate L0 and full UVS execution.
    run(sys.executable,'-B',repo/'benchmarks/lint.py',cwd=project/'sim',label='full_class_l0')
    snap={str(file.relative_to(project)):file.read_bytes() for file in project.rglob('*')if file.is_file()}
    copy=work/'env';shutil.copytree(env,copy)
    assert all((copy/f.relative_to(env)).read_bytes()==f.read_bytes()for f in env.rglob('*')if f.is_file())
    # Exact established P08 Verilator-adapter changes; production generated
    # interface/decoder/monitor logic and SCB are not rewritten. The event
    # transport is relayed at the same edge; the actual RM is an independent
    # echo expression in its permitted test-owned user-code section.
    replace(copy/'dut_monitor.sv','-> vif.mon_step_ev;','-> mon_step_ev;',1)
    replace(copy/'dut_rm.sv','@(vif.mon_step_ev)','@(mon_step_ev)',2)
    replace(copy/'dut_rm.sv','const ref dut_txn win','input dut_txn win',1)
    replace(copy/'dut_driver.sv','            #0;','            #1ps;',1)
    rm=copy/'dut_rm.sv';raw=rm.read_text();start=raw.index('// USER_CODE_BEGIN: rm0');end=raw.index('// USER_CODE_END: rm0',start)
    put(rm,raw[:start]+'''// USER_CODE_BEGIN: rm0
        exp_txn.rsp_data = in_txn.req_data;
        exp_txn.check_rsp_data = 1'b1;
        '''+raw[end:])
    assert (copy/'dut_if.sv').read_bytes()==generated.read_bytes()
    assert (copy/'dut_scenario.svh').read_bytes()==decoder.read_bytes()
    assert (copy/'dut_scb.sv').read_bytes()==(env/'dut_scb.sv').read_bytes()
    # Reuse the verified P08 actual class harness. Add only replay dispatch
    # and an independent physical wire observer; no driver is started in the
    # scenario mode and it is forbidden to synthesize ACCEPT or F06 evidence.
    harness=work/'tagged_bench.sv';h=bench(True)
    old='if(!$value$plusargs("CASE=%s",scenario))$fatal(1,"Missing CASE");'
    assert h.count(old)==1;h=h.replace(old,'if(!$value$plusargs("CASE=%s",scenario)) scenario="s13_replay";')
    old='        if(scenario=="request_unstable") begin'
    assert h.count(old)==1;h=h.replace(old,'''        if (scenario=="s13_epoch_probe") begin
            $display("[S13_PHYSICAL_INITIAL_EPOCH] %0d",pins.ut_epoch);
            dut_scb::end_events();
            $finish;
        end else if (scenario=="s13_replay") begin
            pins.s13_run_plusargs();
        end else if(scenario=="request_unstable") begin''')
    old='    always #5 clk=~clk;'
    assert h.count(old)==1;h=h.replace(old,old+'''
    // Additional independent physical pin sampling; not used as input for
    // monitor/scoreboard/receipt. Compare actual tag and payload on the wire.
    always @(posedge clk) if(!pins.is_reset_active()) begin
        if(pins.req_valid && pins.req_ready)
            $display("[S13_WIRE_ACCEPT] E=%0d S=%0d D=%0d",pins.req_epoch,pins.req_seq,pins.req_data);
        if(pins.rsp_valid && pins.rsp_ready)
            $display("[S13_WIRE_COMPLETE] E=%0d S=%0d D=%0d",pins.rsp_epoch,pins.rsp_seq,pins.rsp_data);
        if(pins.kill)$display("[S13_WIRE_KILL] E=%0d S=%0d D=0",pins.kill_epoch,pins.kill_seq);
        if(pins.flush)$display("[S13_WIRE_FLUSH]");
    end
''')
    put(harness,h);obj=work/'obj'
    run(verilator,'--binary','--timing','-Wno-fatal','--timescale','1ns/1ps','-CFLAGS','-std=c++20','-j','1','--top-module','p08_dynamic','--Mdir',obj,'-I'+str(copy),src,harness,cwd=work,label='actual_component_build',timeout=360)
    binary=obj/'Vp08_dynamic'
    # Test setup measures the actual initial reset epoch from the generated
    # interface in a separate run. Scenario itself contains explicitly
    # declared physical tag values. There is NO runtime tag invention.
    probe=run(binary,'+CASE=s13_epoch_probe','+SVUT_EVENT_RUN=epoch_probe','+SVUT_EVENT_TASK=epoch_probe',cwd=work,label='physical_epoch_probe')
    m=re.search(r'\[S13_PHYSICAL_INITIAL_EPOCH\] (\d+)',probe.stdout);assert m
    epoch=int(m[1]);assert 0<epoch<1<<64
    def request(seq,data,tag_epoch=epoch,ready=0):return f'wait=2 pin.req_valid=1 pin.req_data={data} pin.req_epoch={tag_epoch} pin.req_seq={seq} pin.rsp_ready={ready}'
    def compile_scenario(name,lines,valid=True):
        text=work/(name+'.stim');put(text,'\n'.join(lines)+'\n');out=work/(name+'-bundle')
        result=run(cli,'scenario',text,'--project',project,'--seed','00042','-o',out,label='compile_'+name,ok=valid)
        if not valid:
            assert 'tagged request must explicitly supply epoch and seq' in result.stderr and not out.exists();return
        layout=json.loads(result.stdout);assert layout['seed']=='00042' and layout['handshake']['mode']=='ordered_tagged'
        return out,layout
    positive,layout=compile_scenario('tagged_positive',[
        'idle=1',request(0,17),request(1,34),
        f'active=0 pin.kill=1 pin.kill_epoch={epoch} pin.kill_seq=1',
        request(2,51),'active=0 pin.flush=1',request(3,85,ready=1),
        'repeat=5 active=0 pin.rsp_ready=1'])
    compile_scenario('missing_epoch',['idle=1','wait=2 pin.req_valid=1 pin.req_data=1 pin.req_seq=0'],False)
    compile_scenario('missing_seq',['idle=1',f'wait=2 pin.req_valid=1 pin.req_data=1 pin.req_epoch={epoch}'],False)
    stale,stale_layout=compile_scenario('tagged_stale',['idle=1',request(0,119,tag_epoch=epoch-1,ready=1),'repeat=5 active=0 pin.rsp_ready=1'])
    def replay(name,bundle,meta,verdict):
        receipt=evidence/(name+'-receipt.json')
        # The external harness exits successfully after emitting a verification
        # verdict, as the existing P08 component bench does. The host receipt
        # is only stimulus transport; an independent native audit must decide.
        actual=run(cli,'scenario','run',project,bundle,'--sim',binary,'--audit',receipt,label=name+'_wire',timeout=120)
        record=json.loads(receipt.read_text());assert record['qualification']=='stimulus_only' and record['build_profile']=='explicit_external_harness'
        assert record['scenario_seed']=='00042' and record['backend_seed_observed']is None
        assert record['rows']==meta['total_cycles'] and record['ticks']==meta['maximum_runtime_ticks']
        assert record['layout_sha256']==meta['layout_sha256'] and record['runtime_fnv64']==meta['runtime_fnv64']
        log=evidence/(name+'-backend.log');put(log,actual.stdout)
        result=json.loads(run(cli,'audit',log,'--json','--event-window',label=name+'_audit',ok=verdict=='COMPLETE').stdout)
        put(evidence/(name+'-audit.json'),json.dumps(result,indent=2))
        assert result['verdict']==verdict and result['elastic']['mode']=='ordered_tagged',(result,actual.stdout[-8000:])
        rs=rows(actual.stdout);assert result['event_evidence']['complete'] and [r['event_seq']for r in rs]==list(range(1,len(rs)+1))
        assert len({r['run_id']for r in rs})==1 and all(r['task_id']=='tc_sanity_00042'for r in rs)
        return actual.stdout,result,record,rs
    log,proof,receipt,events=replay('positive',positive,layout,'COMPLETE')
    assert phy(log,'ACCEPT')==[(epoch,0,17),(epoch,1,34),(epoch,2,51),(epoch,3,85)]
    assert phy(log,'COMPLETE')==[(epoch,3,85)] and phy(log,'KILL')==[(epoch,1,0)] and log.count('[S13_WIRE_FLUSH]')==1
    summary=proof['elastic'];assert (summary['accepted'],summary['cancelled'],summary['completed'],summary['errors'])==(4,3,1,0),summary
    assert receipt['accepted']==4 and 'P08_ACTUAL_COVERAGE IN=4 OUT=1 DRIVER_ACCEPT=0' in log
    assert [e['field']for e in events if e['event']=='CANCEL']==['KILL','FLUSH','FLUSH']
    obligation=proof['obligations'][0];assert obligation['field']=='rsp_data' and obligation['required']==obligation['checked']==1 and obligation['missed']==0
    log,proof,receipt,events=replay('stale',stale,stale_layout,'FAIL')
    assert phy(log,'ACCEPT')==[(epoch-1,0,119)] and receipt['accepted']==1 and 'P08_ACTUAL_COVERAGE IN=1 OUT=0 DRIVER_ACCEPT=0' in log
    assert '[FLOW_ISSUE] KIND=REQUEST_TAG ' in log and '[FLOW_ISSUE] KIND=STALE ' in log
    assert proof['elastic']['errors']>0 and proof['elastic']['completed']==0
    assert all((project/name).read_bytes()==content for name,content in snap.items()),'production generated source mutated'
print('S13/P08 tagged actual wire replay, kill+flush, independent F06 denominator, malformed/stale physical identity PASS; complete TB L0, actual two-state component scope only')
