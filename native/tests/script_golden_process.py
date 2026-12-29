"""F11 actual approved local Python subprocess containment, Linux target.
No network, filesystem sandbox or malicious arbitrary-code claim. Check
ordinary subprocess completion, denied new-session escape, lingering group
child and timeout/cancel all suppress delayed local marker writes.
"""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time
if sys.platform!="linux":
    print("Linux-only process-group containment fixture; Windows Job runtime separate")
    sys.exit(0)
cli=Path(sys.argv[1]).resolve();python=Path(sys.executable).resolve()
def run(*args,ok=True):
    r=subprocess.run([str(cli),*map(str,args)],capture_output=True,text=True,timeout=30)
    assert (r.returncode==0)==ok,(args,r.returncode,r.stdout[-2000:],r.stderr[-2000:])
    return json.loads(r.stdout)
with tempfile.TemporaryDirectory(prefix='f11-orphan-')as td:
    root=Path(td);source=root/'tiny.sv';project=root/'project'
    source.write_text('module tiny(input logic clk,rst_n,a,output logic y);assign y=a;endmodule\n')
    run('project-ir','create',source,project,'--clk','clk','--rst','rst_n')
    script=root/'approved.py'
    script.write_text('''import argparse,hashlib,json,os,subprocess,sys,time
from pathlib import Path
p=argparse.ArgumentParser();p.add_argument("--svut-phase");p.add_argument("--svut-request");p.add_argument("--svut-request-sha256")
a,extra=p.parse_known_args();assert extra[0]=="--"
mode,marker,started=extra[1:]
child=[sys.executable,"-c","import time;from pathlib import Path;time.sleep(2);Path("+repr(marker)+").write_text('escaped')"]
Path(started).write_text("actually executing")
if mode=="ordinary":
    subprocess.run([sys.executable,"-c","print('ordinary child')"],stdout=subprocess.PIPE,stderr=subprocess.PIPE,check=True)
elif mode=="escape":
    for escape in (lambda:os.setsid(),lambda:os.setpgid(0,0)):
        try:escape()
        except PermissionError:pass
        else:raise AssertionError("process-group escape should be denied")
    try:subprocess.Popen(child,start_new_session=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    except PermissionError:pass
    else:raise AssertionError("detached child should be denied")
elif mode in ("orphan","timeout","cancel"):
    subprocess.Popen(child,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    if mode!="orphan":time.sleep(40)
r=json.loads(Path(a.svut_request).read_text())
print(json.dumps({"schema":"svut.script-golden.response.v1","nonce":r["nonce"],"request_sha256":a.svut_request_sha256,"scene_source":"idle=1\\nactive=1 pin.a=1\\nidle=2\\n"}))
''')
    def plan(mode,timeout=10):
        session=root/mode;marker=root/(mode+'.delayed');started=root/(mode+'.started')
        plan=run('script-golden','plan-input',project,'--session',session,'--python',python,'--script',script,
                 '--args',json.dumps([mode,str(marker),str(started)]),'--seed','00042','--timeout',timeout)
        assert not started.exists() and not marker.exists()
        return session,plan['plan_sha256'],marker,started
    for mode,ok in [('ordinary',True),('escape',True),('orphan',False),('timeout',False)]:
        session,digest,marker,started=plan(mode,1 if mode=='timeout'else 10)
        result=run('script-golden','generate',session,'--approve',digest,ok=ok)
        assert started.exists()
        time.sleep(2.3);assert not marker.exists(),mode
        if ok:assert result['status']=='INPUT_READY'
        else:
            assert result['status']=='SCRIPT_FAILED' and not result['golden_match']
            proof=result['script_execution']['process']
            assert proof['orphaned'] if mode=='orphan' else proof['timeout'],proof
    session,digest,marker,started=plan('cancel',30)
    proc=subprocess.Popen([str(cli),'script-golden','generate',str(session),'--approve',digest],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    deadline=time.monotonic()+5
    while not started.exists() and time.monotonic()<deadline:time.sleep(.02)
    assert started.exists();time.sleep(.1);proc.terminate()
    stdout,stderr=proc.communicate(timeout=10);assert proc.returncode!=0,(stdout,stderr)
    result=json.loads(stdout);assert result['status']=='SCRIPT_FAILED' and result['script_execution']['process']['cancelled']
    time.sleep(2.3);assert not marker.exists()
print('Actual approved Python ordinary child success; setsid/setpgid/new-session denied; orphan, timeout and SIGTERM cancel kill owned descendants before delayed writes')
