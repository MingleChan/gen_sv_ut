"""F11 test-first: approved real Python creates inputs, true generated
S13/P08 DUT+monitor/SCB captures input-only physical evidence, then separately
approved Python computes independent wide-bit golden and native F08 matches.
No SV RM user code. Actual limited Verilator class adapter, full original TB L0.
"""
import argparse
import contextlib
import hashlib
import json
import os
import uuid
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
from p08_protocol import rtl,config
from p08_class import bench,replace

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('cli',type=Path);parser.add_argument('repo',type=Path);parser.add_argument('verilator',type=Path)
parser.add_argument('--evidence',type=Path,required=True);parser.add_argument('--retain-fixture',type=Path)
a=parser.parse_args();cli=a.cli.resolve();repo=a.repo.resolve();verilator=a.verilator.resolve();python=Path(sys.executable).resolve()
a.evidence.mkdir(parents=True,exist_ok=True);evidence=Path(tempfile.mkdtemp(prefix='f11-',dir=a.evidence.resolve()))
def put(p,s):p.write_text(s,encoding='utf-8')
def dump(p,j):put(p,json.dumps(j,ensure_ascii=False,indent=2)+'\n')
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def run(*argv,label,cwd=None,ok=True,timeout=120):
    argv=list(map(str,argv));print('F11 actual',label,argv,flush=True)
    # Tool compiler stderr may contain non-UTF8 localized diagnostics.
    # Actual CLI stdout protocol JSON remains strict UTF8 to parsing.
    p=subprocess.run(argv,cwd=cwd,capture_output=True,timeout=timeout)
    p.stdout=p.stdout.decode("utf-8",errors="replace" if argv[0]!=str(cli) else "strict")
    p.stderr=p.stderr.decode("utf-8",errors="replace")
    put(evidence/(label+'.log'),'COMMAND: '+repr(argv)+'\nEXIT:'+str(p.returncode)+'\n'+p.stdout+'\n'+p.stderr)
    assert (p.returncode==0)==ok,(label,p.returncode,p.stdout[-6000:],p.stderr[-9000:])
    return p
def obj(*argv,**kw):return json.loads(run(*argv,**kw).stdout)
def sub(s,old,new):
    assert s.count(old)==1,(old,s.count(old))
    return s.replace(old,new)
descriptor=(a.retain_fixture.absolute().parent.resolve()/a.retain_fixture.name)if a.retain_fixture else None
prior_descriptor=None
if descriptor:
    descriptor.parent.mkdir(parents=True,exist_ok=True)
    # CTest can repeat in the same build tree. Never destroy the previous
    # fixture or overwrite a user-supplied descriptor. Only recognize our own
    # exact test output shape and sibling fixture prefix; preserve it until
    # a replacement has passed the entire actual CLI suite.
    if descriptor.exists() or descriptor.is_symlink():
        assert descriptor.is_file() and not descriptor.is_symlink(),descriptor
        prior_descriptor=descriptor.read_bytes();prior=json.loads(prior_descriptor.decode('utf8'))
        assert set(prior)=={'project','sim','python','input_script','compare_script','input_args','compare_args','seed','case','timeout','max_output'},prior
        oldroot=Path(prior['project']).parent
        assert oldroot.parent==descriptor.parent and oldroot.name.startswith('f11-ui-fixture-') and not oldroot.is_symlink(),prior
        assert Path(prior['project'])==oldroot/'project' and Path(prior['sim'])==oldroot/'obj/Vp08_dynamic',prior
        assert Path(prior['input_script'])==Path(prior['compare_script'])==oldroot/'中文 independent oracle.py',prior
        assert prior['input_args']==prior['compare_args'] and prior['input_args'][0]==str(oldroot/'fresh GUI approvals.log'),prior
    workspace=contextlib.nullcontext(tempfile.mkdtemp(prefix='f11-ui-fixture-',dir=descriptor.parent))
else:
    workspace=tempfile.TemporaryDirectory(prefix='f11-native-')
with workspace as td:
    root=Path(td);script=root/'中文 independent oracle.py';marker=root/'approved script calls';literal='中文 空格 ; echo should-not-execute $(never)';evidence_marker=root/'must_not_exist'
    # Script computes from physical input snapshots only. Its response is
    # generated in the actual chosen Python interpreter; no expected values
    # are taken from the DUT output or generated SV RM.
    put(script,'''import argparse,hashlib,json,sys,time
from pathlib import Path
p=argparse.ArgumentParser()
p.add_argument("--svut-phase");p.add_argument("--svut-request");p.add_argument("--svut-request-sha256")
a,extra=p.parse_known_args()
assert extra[0]=="--"
marker,literal,mode=extra[1:]
with open(marker,"a",encoding="utf8")as f:f.write(a.svut_phase+" "+literal+"\\n")
raw=Path(a.svut_request).read_bytes()
assert hashlib.sha256(raw).hexdigest()==a.svut_request_sha256
r=json.loads(raw)
assert r["schema"]=="svut.script-golden.request.v1" and r["phase"]==a.svut_phase
if mode=="crash": raise RuntimeError("intentional crash")
if mode=="empty":sys.exit(0)
if mode=="timeout":time.sleep(40)
if mode=="overflow":sys.stdout.write("x"*2000000);sys.exit(0)
response={"schema":"svut.script-golden.response.v1","nonce":r["nonce"],"request_sha256":a.svut_request_sha256}
if a.svut_phase=="input":
    assert r["seed"]=="00042"
    values=[str((1<<128)+17),str((1<<100)+37),str((1<<64)+257)]
    response["scene_source"]="idle=1\\n"+"".join("wait=2 pin.req_valid=1 pin.rsp_ready=1 pin.req_data="+value+"\\nrepeat=3 active=0 pin.rsp_ready=1\\n" for value in values)
else:
    # Input-only request: actual outputs, complete raw capture paths and
    # sideband ACTUAL bits must never be given to this reference function.
    assert "raw_capture" not in r and "actual_bits" not in json.dumps(r)
    binding=dict(r["golden_binding"]);outports={v["field"]:v for v in binding.pop("ports")}
    inputs={v["name"]:v["port_id"]for v in r["input_ports"]}
    samples={(v["epoch"],v["tick"]):v["values"]for v in r["samples"]}
    accepted={(v["channel"],v["epoch"],v["input_seq"]):v for v in r["accepts"]}
    gold=[]
    for o in r["obligations"]:
        if o["cancelled"]or o["state"]=="unreached":continue
        assert o["field"]=="rsp_data"
        port=outports[o["field"]]
        sample=accepted[(o["channel"],o["epoch"],o["input_seq"])]
        request_bits=samples[(sample["epoch"],sample["tick"])][inputs["req_data"]]
        # Independently authored echo algorithm in arbitrary precision:
        # parse exact 129-bit captured input, produce width-exact bits.
        expected=format(int(request_bits,2),f"0{port['width']}b")
        gold.append({k:o[k]for k in ["param_group","channel","epoch","input_seq","beat","field","mask","state","waiver_reason"]}|port|{"expected_bits":expected})
    assert len(gold)==3 and all(len(v["expected_bits"])==129 for v in gold)
    gold.reverse()
    if mode=="duplicate":gold.append(dict(gold[-1]))
    if mode=="wrong_epoch":gold[0]["epoch"]="999999"
    if mode=="wrong_seq":gold[0]["input_seq"]="999999"
    if mode=="wrong_beat":gold[0]["beat"]="99"
    if mode=="old_scene":binding["scene_layout_sha256"]="0"*64
    response["golden"]=binding|{"rows":gold}
if mode=="stale":response["nonce"]="old-run"
print(json.dumps(response,ensure_ascii=False))
''')
    source=root/'wide.sv';project=root/'project';decl=root/'protocol.json'
    # Genuine 129-bit ordered P08 buffer, real request/response pins.
    put(source,rtl(False).replace('[7:0]','[128:0]').replace('int req_stall=0, latency=1;','int req_stall=2, latency=1;'))
    declaration=config(False);declaration.update(wait_ready=2,wait_available=8,wait_consume=32);dump(decl,declaration)
    doc=obj(cli,'project-ir','create',source,project,'--clk','clk','--rst','rst_n','--edge','posedge','--rst_pol','low','--elastic',decl,label='generate')
    env=project/'tb/env';assert '[SVUT_F08_BEGIN_V1]'in (env/'dut_scb.sv').read_text()
    run(sys.executable,'-B',repo/'benchmarks/lint.py',cwd=project/'sim',label='actual_full_l0')
    copy=root/'env';shutil.copytree(env,copy)
    replace(copy/'dut_monitor.sv','-> vif.mon_step_ev;','-> mon_step_ev;',1)
    replace(copy/'dut_rm.sv','@(vif.mon_step_ev)','@(mon_step_ev)',2)
    replace(copy/'dut_rm.sv','const ref dut_txn win','input dut_txn win',1)
    replace(copy/'dut_driver.sv','            #0;','            #1ps;',1)
    # The original RM remains untouched; F11 capture never runs it.
    for name in ('dut_if.sv','dut_scenario.svh','dut_scb.sv','dut_protocol.sv','dut_txn.sv'):
        assert (copy/name).read_bytes()==(env/name).read_bytes()
    h=bench(False)
    h=sub(h,'if(!$value$plusargs("CASE=%s",scenario))$fatal(1,"Missing CASE");',
        'if(!$value$plusargs("CASE=%s",scenario)) scenario="s13_replay";')
    h=sub(h,'''        mon.connect_obligations(scb);
        mon.add_rm_in_mbx(in_box);
        rm.bind_channels(pins,in_box,exp_box,logger);
        dut_scb::begin_events();''','''        dut_scb::begin_events();
        mon.connect_obligations(scb);
        scb.f08_require_mode();''')
    h=sub(h,'            rm.run();','            begin /* no SV RM, external reference */ end')
    h=sub(h,'        if(scenario=="request_unstable") begin','''        if (scenario=="s13_replay") pins.s13_run_plusargs();
        else if(scenario=="request_unstable") begin''')
    h=sub(h,'        $display("[TB_TOP] SIMULATION %s", (observer&&pass)?"PASS":"FAIL");','''        if(observer&&pass&&dut_scb::f08_mode())$display("[TB_TOP] OFFLINE_CAPTURE_COMPLETE");
        else $display("[TB_TOP] SIMULATION %s", (observer&&pass)?"PASS":"FAIL");''')
    harness=root/'harness.sv';put(harness,h);objdir=root/'obj'
    run(verilator,'--binary','--timing','-Wno-fatal','--timescale','1ns/1ps','-CFLAGS','-std=c++20','-j','1','--top-module','p08_dynamic','--Mdir',objdir,'-I'+str(copy),source,harness,cwd=root,label='actual_component_build',timeout=400)
    binary=objdir/'Vp08_dynamic'
    def calls():return marker.read_text().splitlines()if marker.exists()else []
    def arg(mode):return json.dumps([str(marker),literal,mode],ensure_ascii=False)
    def plan_input(name,mode='normal',**kwargs):
        session=root/('会话 '+name)
        args=[cli,'script-golden','plan-input',project,'--session',session,'--python',kwargs.get('python',python),
            '--script',kwargs.get('script',script),'--args',arg(mode),'--seed','00042','--timeout',kwargs.get('timeout',30)]
        if 'cap'in kwargs:args+=['--max-output',kwargs['cap']]
        before=calls();plan=obj(*args,label=name+'_input_plan')
        assert calls()==before and plan['status']=='WAIT_APPROVAL'
        assert plan['plan']['argv'][-3:]==[str(marker),literal,mode]
        assert plan['plan']['script']['sha256']==sha(kwargs.get('script',script))
        assert plan['plan']['interpreter']['sha256']==sha(kwargs.get('python',python))
        return session,plan['plan_sha256']
    def generate(session,digest,ok=True,label=None):
        return run(cli,'script-golden','generate',session,'--approve',digest,label=label or session.name+'_generate',ok=ok)
    def capture(session,sim=binary):
        p=obj(cli,'script-golden','capture',session,'--case','tc_sanity','--sim',sim,label=session.name+'_capture')
        assert p['status']=='CAPTURED_PENDING' and not p['golden_match'] and p['formal_signoff']is False
        assert p['raw_audit']['verdict']=='INCOMPLETE' and p['capture_sha256']
        return p
    def plan_compare(session,mode='normal'):
        before=calls();plan=obj(cli,'script-golden','plan-compare',session,'--python',python,'--script',script,'--args',arg(mode),'--timeout',30,label=session.name+'_compare_plan')
        assert calls()==before and plan['status']=='WAIT_APPROVAL'
        assert plan['plan']['argv'][-3:]==[str(marker),literal,mode]
        return plan['plan_sha256']
    def compare(session,digest,ok=True,label=None):
        return run(cli,'script-golden','compare',session,'--approve',digest,label=label or session.name+'_compare',ok=ok)
    session,digest=plan_input('normal');generate(session,'0'*64,False,'input_wrong_approval')
    assert not calls()
    generated=json.loads(generate(session,digest).stdout);assert generated['status']=='INPUT_READY'
    assert calls()==['input '+literal]
    generate(session,digest,False,'input_replay_approval');assert len(calls())==1
    pending=capture(session)
    compare(session,'0'*64,False,'compare_without_plan');assert len(calls())==1
    compare_digest=plan_compare(session)
    compare(session,'0'*64,False,'compare_wrong_approval');assert len(calls())==1
    result=json.loads(compare(session,compare_digest).stdout)
    assert result['status']=='COMPLETE' and result['golden_match'] and result['formal_signoff']is False
    assert result['f08']['required']==result['f08']['checked']==3 and result['f08']['physical_identity_verified']
    assert result['f08']['raw_audit']['verdict']=='INCOMPLETE' and not result['f08']['judgment']['formal_pass']
    assert calls()==['input '+literal,'compare '+literal]
    compare(session,compare_digest,False,'compare_replay_approval');assert len(calls())==2
    verified=obj(cli,'script-golden','verify',session,project,label='verify_complete')
    assert verified['status']=='VERIFIED' and len(calls())==2
    assert not evidence_marker.exists()
    def normal_capture(name,mode='normal',sim=binary):
        s,d=plan_input(name);generate(s,d);capture(s,sim);return s,plan_compare(s,mode)
    fault=root/'physical-corrupt';put(fault,'#!'+sys.executable+'\nimport os,sys\np='+repr(str(binary))+'\nos.execv(p,[p,*sys.argv[1:],"+CORRUPT"])\n');fault.chmod(0o700)
    s,d=normal_capture('actual_corrupt',sim=fault);failed=json.loads(compare(s,d,False).stdout)
    assert failed['status']=='FAIL' and failed['f08']['diff']==3 and not failed['golden_match']
    for mode in ('duplicate','wrong_epoch','wrong_seq','wrong_beat','old_scene','stale'):
        s,d=normal_capture(mode,mode);p=compare(s,d,False)
        assert json.loads(p.stdout)['status']!='COMPLETE'
    for mode,kw in [('crash',{}),('empty',{}),('timeout',{'timeout':1}),('overflow',{'cap':65536}),('stale',{})]:
        s,d=plan_input('input_'+mode,mode,**kw);start=time.monotonic()
        p=generate(s,d,False)
        assert json.loads(p.stdout)['status']!='INPUT_READY'
        if mode=='timeout':assert time.monotonic()-start<10
    missing=root/'missing.py'
    run(cli,'script-golden','plan-input',project,'--session',root/'missing','--python',python,'--script',missing,'--args',arg('normal'),'--seed','00042',label='missing_script',ok=False)
    edit_script=root/'edit.py';shutil.copy2(script,edit_script)
    s,d=plan_input('changed_script',script=edit_script);before=calls();put(edit_script,edit_script.read_text()+'\n# changed\n')
    generate(s,d,False);assert calls()==before
    s,d=normal_capture('changed_capture');before=calls();raw=s/'capture.json.f08.log'
    assert raw.is_file() and sha(raw)
    with raw.open('a')as f:f.write('modified\n')
    compare(s,d,False);assert calls()==before
    assert not evidence_marker.exists()
    if descriptor:
        # Real original project/source/script/binary stay at their exact
        # tested absolute paths. All other directories are fixture-created
        # transient sessions/build objects; do not duplicate large trees.
        original={source,project,script,objdir}
        for item in root.iterdir():
            if item not in original:
                if item.is_dir()and not item.is_symlink():shutil.rmtree(item)
                else:item.unlink()
        for item in objdir.iterdir():
            if item!=binary:
                if item.is_dir()and not item.is_symlink():shutil.rmtree(item)
                else:item.unlink()
        gui_marker=root/'fresh GUI approvals.log'
        fixture={'project':str(project),'sim':str(binary),'python':str(python),
            'input_script':str(script),'compare_script':str(script),'input_args':[str(gui_marker),literal,'normal'],
            'compare_args':[str(gui_marker),literal,'normal'],'seed':'00042','case':'tc_sanity','timeout':30,'max_output':1024*1024}
        if prior_descriptor is None:
            with descriptor.open('x',encoding='utf8') as out:json.dump(fixture,out,ensure_ascii=False,indent=2)
        else:
            assert not descriptor.is_symlink() and descriptor.read_bytes()==prior_descriptor,'prior fixture descriptor changed during run'
            archive=descriptor.with_name(descriptor.name+'.prior-'+uuid.uuid4().hex)
            with archive.open('xb')as out:out.write(prior_descriptor)
            staging=descriptor.with_name(descriptor.name+'.new-'+uuid.uuid4().hex)
            with staging.open('x',encoding='utf8')as out:json.dump(fixture,out,ensure_ascii=False,indent=2)
            assert not descriptor.is_symlink() and descriptor.read_bytes()==prior_descriptor
            os.replace(staging,descriptor)
print('F11 true Python pregen + actual 129-bit P08 capture + separately approved independent Python F08 golden, all approvals/failure/stale/key gates, LIMITED actual component; no SV RM')
