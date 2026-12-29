"""Real generated S13 replay + P08 physical monitor/SCB + F06 floor + host F08.
The full unmodified generated TB receives L0 elaboration; actual two-state
Verilator component harness adapts only documented virtual-interface/event
syntax, not the physical monitor/SCB, matcher or golden results. Explicit
external harness is limited qualification, never commercial formal signoff.
"""
import argparse
import contextlib
import hashlib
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
parser.add_argument('cli',type=Path);parser.add_argument('repo',type=Path)
parser.add_argument('verilator',type=Path);parser.add_argument('--evidence',type=Path,required=True)
parser.add_argument('--retain-fixture',type=Path,help='Retain untouched untagged real simulator and input descriptor for the actual Qt test')
parser.add_argument('--key-drift-probe',action='store_true',help='Independent actual E03/F08 cross-key integrity negative')
args=parser.parse_args();cli=args.cli.resolve();repo=args.repo.resolve();verilator=args.verilator.resolve()
evidence_root=args.evidence.resolve();evidence_root.mkdir(parents=True,exist_ok=True)
evidence=Path(tempfile.mkdtemp(prefix='run-',dir=evidence_root)).resolve()
print('F08 actual evidence',evidence,flush=True)

def run(*argv,label,ok=True,cwd=None,timeout=120):
    argv=list(map(str,argv));print('F08 actual',label,argv,flush=True)
    result=subprocess.run(argv,cwd=cwd,text=True,capture_output=True,timeout=timeout)
    (evidence/(label+'.log')).write_text('COMMAND: '+repr(argv)+'\nEXIT: '+str(result.returncode)+'\n'+result.stdout+'\n'+result.stderr,encoding='utf-8')
    assert (result.returncode==0)==ok,(label,result.returncode,result.stdout[-5000:],result.stderr[-8000:])
    return result

def put(path,text):path.write_text(text,encoding='utf-8')
def dump(path,obj):put(path,json.dumps(obj,indent=2)+'\n')
def sub(text,old,new):
    assert text.count(old)==1,(old,text.count(old))
    return text.replace(old,new)
def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def physical(log,kind):
    return [int(m)for m in re.findall(r'\[F08_WIRE_'+kind+r'\] D=(\d+)',log)]

fixture_root=None
if args.retain_fixture:
    fixture_parent=args.retain_fixture.resolve().parent/'f08-ui-fixtures'
    fixture_parent.mkdir(parents=True,exist_ok=True)
    fixture_root=Path(tempfile.mkdtemp(prefix='run-',dir=fixture_parent))
    scope=contextlib.nullcontext(str(fixture_root))
else:
    scope=tempfile.TemporaryDirectory(prefix='f08-formal-')
with scope as td:
    root=Path(td)
    for tagged in (False,True):
        mode='tagged' if tagged else 'untagged';work=root/mode;work.mkdir()
        source=work/'dut.sv';decl=work/'protocol.json';project=work/'project'
        put(source,rtl(tagged).replace('int req_stall=0, latency=1;','int req_stall=2, latency=1;'))
        declaration=config(tagged);declaration.update(wait_ready=2,wait_available=8,wait_consume=32)
        dump(decl,declaration)
        doc=json.loads(run(cli,'project-ir','create',source,project,'--clk','clk','--rst','rst_n','--edge','posedge','--rst_pol','low','--elastic',decl,label=mode+'_generate').stdout)
        env=project/'tb/env';assert '[SVUT_F08_BEGIN_V1]'in (env/'dut_scb.sv').read_text()
        assert '[TB_TOP] OFFLINE_CAPTURE_COMPLETE'in (project/'tb/tb_top.sv').read_text()
        # Exact full original generated environment static elaboration first.
        run(sys.executable,'-B',repo/'benchmarks/lint.py',cwd=project/'sim',label=mode+'_full_l0')
        snap={str(f.relative_to(project)):sha(f)for f in project.rglob('*')if f.is_file()}
        copy=work/'env';shutil.copytree(env,copy)
        replace(copy/'dut_monitor.sv','-> vif.mon_step_ev;','-> mon_step_ev;',1)
        replace(copy/'dut_rm.sv','@(vif.mon_step_ev)','@(mon_step_ev)',2)
        replace(copy/'dut_rm.sv','const ref dut_txn win','input dut_txn win',1)
        replace(copy/'dut_driver.sv','            #0;','            #1ps;',1)
        rm=copy/'dut_rm.sv';raw=rm.read_text()
        start=raw.index('// USER_CODE_BEGIN: rm0');end=raw.index('// USER_CODE_END: rm0',start)
        put(rm,raw[:start]+'''// USER_CODE_BEGIN: rm0
        exp_txn.rsp_data = in_txn.req_data;
        exp_txn.check_rsp_data = 1'b1;
        $display("[F08_RM_EXECUTED]");
        '''+raw[end:])
        for name in ('dut_if.sv','dut_scenario.svh','dut_scb.sv','dut_protocol.sv','dut_txn.sv'):
            assert (copy/name).read_bytes()==(env/name).read_bytes(),name
        h=bench(tagged)
        h=sub(h,'if(!$value$plusargs("CASE=%s",scenario))$fatal(1,"Missing CASE");',
              'if(!$value$plusargs("CASE=%s",scenario)) scenario="s13_replay";')
        h=sub(h,'''        mon.connect_obligations(scb);
        mon.add_rm_in_mbx(in_box);
        rm.bind_channels(pins,in_box,exp_box,logger);
        dut_scb::begin_events();''','''        dut_scb::begin_events();
        mon.connect_obligations(scb);
        if (!dut_scb::f08_mode()) begin
            mon.add_rm_in_mbx(in_box);
            rm.bind_channels(pins,in_box,exp_box,logger);
        end else scb.f08_require_mode();''')
        h=sub(h,'            rm.run();','            begin if (!dut_scb::f08_mode()) rm.run(); end')
        h=sub(h,'        if(scenario=="request_unstable") begin','''        if (scenario=="s13_epoch_probe") begin
            $display("[F08_PHYSICAL_EPOCH] %0d",pins.ut_epoch);
            dut_scb::end_events();
            $finish;
        end else if (scenario=="s13_replay") pins.s13_run_plusargs();
        else if(scenario=="request_unstable") begin''')
        h=sub(h,'    always #5 clk=~clk;','''    always #5 clk=~clk;
    // Independent raw physical observer for fixture evidence only; never
    // feeds monitor, SCB, F06 denominator or external matcher.
    always @(posedge clk) if(!pins.is_reset_active()) begin
        if(pins.req_valid && pins.req_ready)
            $display("[F08_WIRE_ACCEPT] D=%0d",pins.req_data);
        if(pins.rsp_valid && pins.rsp_ready)
            $display("[F08_WIRE_COMPLETE] D=%0d",pins.rsp_data);
    end''')
        h=sub(h,'        $display("[TB_TOP] SIMULATION %s", (observer&&pass)?"PASS":"FAIL");','''        if (observer&&pass&&dut_scb::f08_mode()) $display("[TB_TOP] OFFLINE_CAPTURE_COMPLETE");
        else $display("[TB_TOP] SIMULATION %s", (observer&&pass)?"PASS":"FAIL");''')
        harness=work/'harness.sv';put(harness,h);obj=work/'obj'
        run(verilator,'--binary','--timing','-Wno-fatal','--timescale','1ns/1ps','-CFLAGS','-std=c++20','-j','1','--top-module','p08_dynamic','--Mdir',obj,'-I'+str(copy),source,harness,cwd=work,label=mode+'_actual_build',timeout=400)
        binary=obj/'Vp08_dynamic'
        probe=run(binary,'+CASE=s13_epoch_probe','+SVUT_EVENT_RUN=epoch_probe','+SVUT_EVENT_TASK=epoch_probe',cwd=work,label=mode+'_epoch_probe')
        m=re.search(r'\[F08_PHYSICAL_EPOCH\] (\d+)',probe.stdout);assert m
        epoch=int(m[1])
        def request(seq,data,ready):
            return f'wait=2 pin.req_valid=1 pin.req_data={data} pin.rsp_ready={ready}'+(f' pin.req_epoch={epoch} pin.req_seq={seq}'if tagged else '')
        if tagged:
            authored=[17,34,51,85]
            expression=['idle=1',request(0,17,0),request(1,34,0),
                f'active=0 pin.kill=1 pin.kill_epoch={epoch} pin.kill_seq=1',
                request(2,51,0),'active=0 pin.flush=1',request(3,85,1),
                'repeat=5 active=0 pin.rsp_ready=1']
            expected=[85]
        else:
            authored=[17,34,85]
            expression=['idle=1',request(0,17,1),'repeat=3 active=0 pin.rsp_ready=1',request(1,34,1),
                'repeat=3 active=0 pin.rsp_ready=1',request(2,85,1),'repeat=5 active=0 pin.rsp_ready=1']
            expected=authored
        scene=work/'scene.stim';bundle=work/'bundle';put(scene,'\n'.join(expression)+'\n')
        layout=json.loads(run(cli,'scenario',scene,'--project',project,'--seed','00042','-o',bundle,label=mode+'_scene').stdout)
        # Preliminary genuine physical identity run. The external expected
        # values are ONLY authored inputs through independent echo algorithm.
        # No ACTUAL/response bits enter the golden generation.
        calibration=evidence/(mode+'_identity_probe.json')
        normal=run(cli,'scenario','run',project,bundle,'--sim',binary,'--audit',calibration,label=mode+'_identity_probe')
        assert '[F08_RM_EXECUTED]'in normal.stdout and physical(normal.stdout,'ACCEPT')==authored
        accepted=[r for r in rows(normal.stdout)if r['event']=='ACCEPT']
        assert len(accepted)==len(authored)
        # For tagged cancellation, the authored last request is the sole
        # uncancelled output. Ordinary untagged preserves each accepted item.
        accepted=accepted[-1:]if tagged else accepted
        binding=json.loads(run(cli,'golden','binding',project,bundle,label=mode+'_binding').stdout)
        port=next(p for p in binding.pop('ports')if p['field']=='rsp_data')
        assert port['width']==8
        goldrows=[]
        for identity,value in zip(accepted,expected):
            goldrows.append({'param_group':binding['parameter_set_id'],'channel':'default','epoch':str(identity['epoch']),
                'input_seq':str(identity['input_seq']),'beat':'0',**port,'mask':'1'*8,'state':'required',
                'expected_bits':format(value,'08b'),'waiver_reason':None})
        gold=work/'vectors.json';goldrows.reverse();dump(gold,dict(binding,rows=goldrows))
        def actual(name,vector=gold,sim=binary,ok=True):
            audit=evidence/(mode+'_'+name+'.json')
            result=run(cli,'scenario','run',project,bundle,'--golden',vector,'--sim',sim,'--case','tc_sanity',
                '--audit',audit,label=mode+'_'+name,ok=ok)
            record=json.loads(audit.read_text());f08=record['f08']
            assert record['golden_match']==ok and f08['formal_signoff']is False and f08['qualification']=='explicit_harness_limited'
            assert not f08['judgment']['formal_pass'] and record['scenario_seed']=='00042'
            assert f08['golden_sha256']==sha(vector)
            capture=Path(str(audit)+'.f08.log');assert capture.is_file() and f08['raw_capture_sha256']==sha(capture)
            raw=capture.read_text();assert '[F08_RM_EXECUTED]'not in raw
            assert '[TB_TOP] SIMULATION PASS'not in raw
            return record,raw,capture
        record,observed,capture=actual('normal')
        f08=record['f08'];assert f08['audit']=='COMPLETE' and f08['independent_floor_match'] and f08['raw_log_verified']
        assert f08['required']==f08['checked']==len(expected) and f08['missed']==f08['diff']==0
        assert f08['cancelled']==(3 if tagged else 0) and f08['raw_audit']['verdict']=='INCOMPLETE'
        assert f08['raw_audit']['offline_capture_complete']
        rawRule=f08['raw_audit']['obligations'][0]
        assert rawRule['required']==len(expected) and rawRule['checked']==0 and rawRule['missed']==len(expected)
        assert f08['combined_audit']['obligations'][0]['checked']==len(expected)
        assert physical(observed,'ACCEPT')==authored and physical(observed,'COMPLETE')==expected
        direct=json.loads(run(cli,'audit',capture,'--json',ok=False,label=mode+'_raw_audit').stdout)
        assert direct['verdict']=='INCOMPLETE' and direct['offline_pending']
        # Physical DUT mutation, not tampering with ACTUAL records or
        # synthesizing expected values: launch actual Verilator simulation
        # with its independent corrupt mode through explicit test wrapper.
        fault=work/'physical-fault';put(fault,'#!'+sys.executable+'\nimport os,sys\np='+repr(str(binary))+'\nos.execv(p,[p,*sys.argv[1:],"+CORRUPT"])\n');fault.chmod(0o700)
        failed,faultlog,_=actual('physical_corrupt',sim=fault,ok=False)
        assert failed['f08']['audit']=='FAIL' and failed['f08']['diff']==len(expected)
        assert physical(faultlog,'COMPLETE')==[v^1 for v in expected]
        # Negative: the DUT and actual P08 events are genuine and unchanged,
        # but a transcript wrapper changes just the offline key and the
        # matching golden row. Aggregate F06 denominators remain identical.
        if args.key_drift_probe and not tagged:
            drift=work/'key-drift.json';changed=[dict(row) for row in goldrows]
            old=changed[0]['input_seq'];changed[0]['input_seq']='999999'
            dump(drift,dict(binding,rows=changed))
            wrapper=work/'physical-key-drift'
            put(wrapper,'#!'+sys.executable+'\nimport json,subprocess,sys\n'
                +'r=subprocess.run(['+repr(str(binary))+',*sys.argv[1:]],capture_output=True,text=True)\n'
                +'for line in r.stdout.splitlines():\n'
                +' if line.startswith("[SVUT_F08_ROW_V1] "):\n'
                +'  j=json.loads(line.split(" ",1)[1])\n'
                +'  if j.get("input_seq")=='+repr(old)+': j["input_seq"]="999999"\n'
                +'  line="[SVUT_F08_ROW_V1] "+json.dumps(j,separators=(",",":"))\n'
                +' print(line)\n'
                +'sys.stderr.write(r.stderr)\nsys.exit(r.returncode)\n')
            wrapper.chmod(0o700)
            failed,_,_=actual('physical_key_drift',vector=drift,sim=wrapper,ok=False)
            assert failed['f08']['audit']!='COMPLETE' and not failed['golden_match']
        # A bad/missing golden cannot reduce the independent denominator.
        wrong=work/'bad-golden.json';mut=[dict(row)for row in goldrows]
        mut[0]['expected_bits']=format(int(mut[0]['expected_bits'],2)^1,'08b');dump(wrong,dict(binding,rows=mut))
        failed,_,_=actual('wrong_golden',vector=wrong,ok=False)
        assert failed['f08']['audit']=='FAIL' and failed['f08']['diff']==1
        if len(goldrows)>1:
            missing=work/'missing.json';dump(missing,dict(binding,rows=goldrows[1:]))
            failed,_,_=actual('missing_golden',vector=missing,ok=False)
            assert failed['f08']['audit']!='COMPLETE' and failed['f08']['required']==len(expected) and failed['f08']['missed']==1
        # Independent negative physical flow evidence is retained even if
        # the external data vector would have matched. No response => FAIL.
        noresponse=work/'no-response';put(noresponse,'#!'+sys.executable+'\nimport os,sys\np='+repr(str(binary))+'\nos.execv(p,[p,*sys.argv[1:],"+NO_RESPONSE"])\n');noresponse.chmod(0o700)
        failed,_,_=actual('physical_no_response',sim=noresponse,ok=False)
        assert failed['f08']['audit']!='COMPLETE' and failed['f08']['raw_audit']['verdict']!='COMPLETE'
        if not tagged:
            # Capture transport negative, not a DUT test: a subprocess tries
            # to emit 129 MiB. Actual pipe must retain a hard 128 MiB prefix
            # and fail without pretending this prefix is complete evidence.
            flood=work/'flood';put(flood,'#!'+sys.executable+'\nimport sys\nchunk=b"x"*(1024*1024)\nfor _ in range(129): sys.stdout.buffer.write(chunk);sys.stdout.buffer.flush()\n');flood.chmod(0o700)
            floodAudit=work/'flood.json'
            run(cli,'scenario','run',project,bundle,'--golden',gold,'--sim',flood,'--audit',floodAudit,label='bounded_transport',ok=False)
            proof=json.loads(floodAudit.read_text());rawPrefix=Path(str(floodAudit)+'.f08.log')
            assert proof['f08']['audit']=='INVALID' and not proof['golden_match']
            assert proof['f08']['capture_overflow'] and proof['f08']['raw_capture_truncated']
            assert rawPrefix.stat().st_size==128*1024*1024 and proof['f08']['raw_capture_sha256']==sha(rawPrefix)
            dump(evidence/'bounded_transport.json',{'retained_bytes':rawPrefix.stat().st_size,'sha256':sha(rawPrefix),'audit':proof['f08']['audit'],'formal_signoff':False})
        assert all(sha(project/name)==digest for name,digest in snap.items()),'formal input modified by F08'
        if args.retain_fixture and not tagged:
            descriptor={'project':str(project.resolve()),'bundle':str(bundle.resolve()),'vectors':str(gold.resolve()),'sim':str(binary.resolve())}
if args.retain_fixture:
    # Publish only after both real DUT tests pass. Keeping original paths is
    # necessary because canonical external RTL references are path-bound.
    assert fixture_root and 'descriptor' in globals()
    shutil.rmtree(fixture_root/'tagged')
    destination=args.retain_fixture.resolve()
    temporary=destination.with_name(destination.name+'.new')
    dump(temporary,descriptor);temporary.replace(destination)
    print('F08 actual GUI fixture descriptor',destination,flush=True)
print('Actual F08 generated monitor/SCB, tagged cancellation, untagged arbitrary row order, independent raw F06 floor, physical corruption & no-response nonpass; explicit limited harness, full original TB L0 only')
