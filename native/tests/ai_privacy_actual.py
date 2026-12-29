"""M01 test-first: real loopback HTTP recorders, no external service/network.
The listener counts accepted TCP sockets (even when no request is sent),
records exact path/headers/body bytes, and deliberately returns bounded
fixture responses. The fixture is not an AI model, and success is transport
qualification only. No mock sender, monkeypatch, or hand-made result.
"""
import argparse
import contextlib
import copy
import hashlib
import http.server
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import threading
import time

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('cli',type=Path);parser.add_argument('--evidence',type=Path,required=True)
parser.add_argument('--ui-test',type=Path,help='Run actual mounted Studio UI while fixture listener is live')
args=parser.parse_args();cli=args.cli.resolve();args.evidence.mkdir(parents=True,exist_ok=True)
evidence=Path(tempfile.mkdtemp(prefix='m01-',dir=args.evidence.resolve()));work=evidence/'work';work.mkdir()
print('M01 actual privacy/transport evidence:',evidence,flush=True)

def sha(data):return hashlib.sha256(data).hexdigest()
def hashfile(p):return sha(p.read_bytes())
def put(path,text):path.write_text(text,encoding='utf-8')
def dump(path,obj):put(path,json.dumps(obj,ensure_ascii=False,indent=2)+'\n')

def obj(result):return json.loads(result.stdout)

class Recorder(http.server.ThreadingHTTPServer):
    daemon_threads=True;allow_reuse_address=True
    def __init__(self):
        self.lock=threading.Lock();self.connections=[];self.requests=[];self.redirect='';self.counter=None;self.release=threading.Event();super().__init__(('127.0.0.1',0),Handler)
    @property
    def address(self):return f'http://127.0.0.1:{self.server_address[1]}'
    def get_request(self):
        sock,peer=super().get_request()
        with self.lock:self.connections.append(peer);self.persist_counter()
        return sock,peer
    def observe(self,record):
        with self.lock:self.requests.append(record);self.persist_counter()
    def persist_counter(self):
        if self.counter is not None:
            p=self.counter.with_suffix('.tmp');dump(p,{'connections':len(self.connections),'requests':len(self.requests)});p.replace(self.counter)
    def counts(self):
        with self.lock:return len(self.connections),len(self.requests)
    def last(self):
        with self.lock:return dict(self.requests[-1])

class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version='HTTP/1.1'
    def log_message(self,*args):pass
    def do_GET(self):
        self.server.observe({'method':'GET','path':self.path,'headers':dict(self.headers),'body':b''});self.send_error(405)
    def do_POST(self):
        # Count body exactly as sent; a prefix, missing/duplicate field, or
        # proxy-style absolute URI cannot accidentally satisfy the oracle.
        lengths=self.headers.get_all('Content-Length')or[]
        if len(lengths)!=1 or not lengths[0].isdigit():self.send_error(400);return
        size=int(lengths[0]);assert 0<size<=4*1024*1024
        self.connection.settimeout(5);data=self.rfile.read(size)
        self.server.observe({'method':'POST','path':self.path,'headers':{k.lower():v for k,v in self.headers.items()},'body':data})
        ok=b'{"choices":[{"message":{"content":"DETERMINISTIC FIXTURE RESPONSE; NOT A REAL MODEL"}}]}'
        status=200;response=ok
        if self.path=='/redirect':status=302;response=b'{"redirect":true}'
        elif self.path=='/fail':status=503;response=b'{"error":"fixture unavailable"}'
        elif self.path=='/slow':time.sleep(2.0)
        elif self.path=='/hold':self.server.release.wait(10)
        elif self.path=='/oversize':response=b'x'*32768
        elif self.path=='/bad-json':response=b'{not json'
        elif self.path=='/bad-status':
            # Real malformed status line: valid-looking digits followed by
            # nonseparator text must not be parsed as authoritative HTTP 200.
            try:self.wfile.write(b'HTTP/1.1 200X invalid\r\nContent-Type: application/json\r\nContent-Length: '+str(len(ok)).encode()+b'\r\nConnection: close\r\n\r\n'+ok);self.wfile.flush()
            except (ConnectionResetError,BrokenPipeError):pass
            self.close_connection=True;return
        elif self.path=='/chunked':
            # A genuine bounded valid HTTP chunked reply. No stream mode.
            try:
                self.send_response(200);self.send_header('Content-Type','application/json');self.send_header('Transfer-Encoding','chunked');self.send_header('Connection','close');self.end_headers()
                for part in (ok[:17],ok[17:42],ok[42:]):self.wfile.write(f'{len(part):x}\r\n'.encode()+part+b'\r\n')
                self.wfile.write(b'0\r\n\r\n');self.wfile.flush()
            except (ConnectionResetError,BrokenPipeError):pass
            self.close_connection=True;return
        try:
            self.send_response(status);self.send_header('Content-Type','application/json');self.send_header('Content-Length',str(len(response)));self.send_header('Connection','close')
            if status==302:self.send_header('Location',self.server.redirect)
            self.end_headers();self.wfile.write(response);self.wfile.flush()
        except (ConnectionResetError,BrokenPipeError):pass
        self.close_connection=True

@contextlib.contextmanager
def recorder():
    server=Recorder();worker=threading.Thread(target=server.serve_forever,daemon=True);worker.start()
    try:yield server
    finally:server.release.set();server.shutdown();server.server_close();worker.join(3)

with recorder()as primary,recorder()as alternate:
    primary.redirect=alternate.address+'/stolen'
    # Simulated proxy itself is also a local recorder; absolutely no external
    # network target or real vendor model is involved in this test.
    env=dict(os.environ)
    for key in ('HTTP_PROXY','HTTPS_PROXY','ALL_PROXY','http_proxy','https_proxy','all_proxy'):env[key]=alternate.address
    env['NO_PROXY']=env['no_proxy']=''
    def run(*argv,label,ok=True,limit=25):
        command=[str(cli),*map(str,argv)];start=time.monotonic();r=subprocess.run(command,cwd=work,text=True,capture_output=True,timeout=limit,env=env)
        (evidence/(label+'.log')).write_text('COMMAND: '+repr(command)+'\nEXIT: '+str(r.returncode)+'\nSECONDS: '+str(time.monotonic()-start)+'\n'+r.stdout+'\n'+r.stderr,encoding='utf-8')
        assert (r.returncode==0)==ok,(label,r.returncode,r.stdout[-5000:],r.stderr[-7000:]);return r
    def counts():return primary.counts(),alternate.counts()
    def unchanged(before):time.sleep(.04);assert counts()==before,(before,counts())
    def one_connection(before,path,body):
        time.sleep(.04);now=counts();assert now==((before[0][0]+1,before[0][1]+1),before[1]),(path,before,now)
        got=primary.last();assert got['method']=='POST'and got['path']==path and got['body']==body,(path,got)
        assert got['headers']['host']==f'127.0.0.1:{primary.server_address[1]}'
        assert got['headers']['content-length']==str(len(body))
        assert got['headers']['content-type'].split(';')[0]=='application/json'
        assert 'proxy-authorization'not in got['headers'] and 'authorization'not in got['headers']
        return got
    def capture(label):
        # Store raw exact local fixture bytes separately from summary JSON.
        for i,server in enumerate((primary,alternate)):
            with server.lock:
                for k,row in enumerate(server.requests):
                    dump(evidence/f'{label}-recorder{i}-{k}.json',{**{x:y for x,y in row.items()if x!='body'},'body_sha256':sha(row['body']),'body_bytes':len(row['body'])})
                    (evidence/f'{label}-recorder{i}-{k}.body').write_bytes(row['body'])
                dump(evidence/f'{label}-recorder{i}-tcp.json',server.connections)
    def create_project(name,sensitive=False):
        root=work/name;root.mkdir();rtl=root/'design.sv';project=root/'project'
        secret='  // api_key=sk-fixture-not-a-real-token-0123456789\n' if sensitive else '  // USER_NOT_SELECTED_SENTINEL_8359\n'
        put(rtl,'module fixture(input logic clk,rst_n,req_valid,input logic [7:0] req_data,output logic [7:0] rsp_data);\n'
                '  // SELECTED_PUBLIC_SENTINEL_4721\n'+secret+'  always_ff @(posedge clk or negedge rst_n) if(!rst_n)rsp_data<=0;else if(req_valid)rsp_data<=req_data;\nendmodule\n')
        doc=obj(run('project-ir','create',rtl,project,'--clk','clk','--rst','rst_n',label=name+'_project'))
        ids=[x['id']for x in doc['sources']if x['kind']=='rtl'];assert len(ids)==1
        managed=next(x['id']for x in doc['sources']if x['kind']=='project_file')
        return project,rtl,doc,ids[0],managed
    project,rtl,doc,source_id,unselected_id=create_project('ordinary')
    def policy_for(root,document,allowed_source,path='/v1/chat/completions',**changes):
        p={'schema':'svut.ai.privacy.v1','project_id':document['project_id'],'project_root_sha256':sha(root.resolve().as_posix().encode()),
           'mode':'loopback','endpoints':[primary.address+path],'models':['fixture-model'],
           'scopes':['note','source'],'source_ids':[allowed_source],'service_label':'fixture',
           'timeout_ms':2500,'max_request_bytes':65536,'max_response_bytes':4096};p.update(changes);return p
    def request_for(path='/v1/chat/completions',**changes):
        r={'schema':'svut.ai.request.v1','endpoint':primary.address+path,'model':'fixture-model','purpose':'diagnosis',
           'sections':[{'kind':'note','text':'Explicit reviewed user note 1234'},{'kind':'source','source_id':source_id,'first_line':2,'last_line':2}]};r.update(changes);return r
    def setup(label,p=None,r=None):
        policy=work/(label+'-policy.json');request=work/(label+'-request.json');session=work/(label+'-session')
        dump(policy,p if p is not None else policy_for(project,doc,source_id));dump(request,r if r is not None else request_for());return policy,request,session
    def plan(label,p=None,r=None,root=project,ok=True):
        policy,request,session=setup(label,p,r);before=counts();result=run('ai','plan',root,'--policy',policy,'--request',request,'--session',session,label=label+'_plan',ok=ok);unchanged(before)
        if not ok:assert not(session/'request.body').exists();return policy,request,session,None,None
        plan=obj(result);assert plan['status']=='WAIT_APPROVAL' and plan['network_attempted']is False and plan['service_label']=='fixture',plan
        digest=plan['plan_sha256'];assert re.fullmatch(r'[0-9a-f]{64}',digest)
        body=(session/'request.body').read_bytes();assert bytes(plan['request_body'],'utf-8')==body and plan['request_sha256']==sha(body)and plan['request_bytes']==len(body)
        payload=json.loads(body);assert payload['model']=='fixture-model' and payload['stream']is False
        assert b'USER_NOT_SELECTED_SENTINEL_8359'not in body and str(project).encode()not in body and str(rtl).encode()not in body
        assert plan['endpoint']==(r or request_for())['endpoint']
        return policy,request,session,plan,body
    def send(label,session,digest,ok=True):return obj(run('ai','send',session,'--approve',digest,label=label+'_send',ok=ok))
    def verify(label,session):
        before=counts();result=obj(run('ai','verify',session,label=label+'_verify'));unchanged(before);assert result['status']=='VERIFIED';return result
    # First *actual* positive gate is deliberately red on the pre-feature CLI.
    p,r,session,draft,wire=plan('valid_once');assert b'SELECTED_PUBLIC_SENTINEL_4721'in wire and b'Explicit reviewed user note 1234'in wire
    assert counts()==((0,0),(0,0))
    before=counts();receipt=send('valid_once',session,draft['plan_sha256']);one_connection(before,'/v1/chat/completions',wire)
    assert receipt['status']=='RECEIVED' and receipt['request_sha256']==sha(wire)and receipt['service_label']=='fixture'and receipt['model_verified']is False
    assert receipt['network_attempted']is True and receipt['request_body_sent']is True and receipt['attempts']==1
    assert 'DETERMINISTIC FIXTURE RESPONSE; NOT A REAL MODEL'in (session/'response.json').read_text()
    audit=json.loads((session/'audit.json').read_text());assert audit['plan_sha256']==draft['plan_sha256'] and audit['request_sha256']==sha(wire)
    assert str(project) not in json.dumps(audit) and 'Explicit reviewed user note 1234' not in json.dumps(audit)
    before=counts();send('replayed_approval',session,draft['plan_sha256'],ok=False);unchanged(before);verify('valid_once',session)
    # The exact private canonical session path is part of this approval.
    # A copied preview with no decision must not become a new independent
    # one-shot send. Also copy a completed session, remove its copied
    # decision/audit/response, and attempt to reuse the same review digest.
    _,_,session,d,body=plan('path_bound_approval');before=counts()
    cloned=work/'relocated-unconsumed-preview';shutil.copytree(session,cloned)
    send('relocated_unconsumed_approval',cloned,d['plan_sha256'],ok=False)
    run('ai','verify',cloned,label='relocated_unconsumed_verify',ok=False)
    run('ai','cancel',cloned,label='relocated_unconsumed_cancel',ok=False)
    assert not(cloned/'decision.json').exists() and not(session/'decision.json').exists();unchanged(before)
    receipt=send('original_path_bound_approval',session,d['plan_sha256']);assert receipt['status']=='RECEIVED'
    one_connection(before,'/v1/chat/completions',body)
    cloned=work/'relocated-consumed-preview';shutil.copytree(session,cloned)
    for artifact in ('decision.json','audit.json','response.json'):(cloned/artifact).unlink()
    before=counts();send('relocated_consumed_approval',cloned,d['plan_sha256'],ok=False)
    run('ai','verify',cloned,label='relocated_consumed_verify',ok=False)
    assert not(cloned/'decision.json').exists();unchanged(before);verify('original_path_bound',session)
    # Explicit cancel, no-config OFF, off policy, denied scope/endpoint/model.
    _,_,cancelled,d,_=plan('cancelled');before=counts();cancel=obj(run('ai','cancel',cancelled,label='cancelled_action'));assert cancel['status']=='CANCELLED' and cancel['network_attempted']is False
    send('cancelled_later_send',cancelled,d['plan_sha256'],ok=False);unchanged(before);verify('cancelled',cancelled)
    _,request,no_policy=setup('no_policy');before=counts();run('ai','plan',project,'--request',request,'--session',no_policy,label='no_policy',ok=False);unchanged(before)
    for name,pv,rv in (
        ('off',policy_for(project,doc,source_id,mode='off',endpoints=[],models=[],scopes=[],source_ids=[]),None),
        ('denied_model',None,request_for(model='unknown-model')),
        ('wrong_project',policy_for(project,doc,source_id,project_root_sha256='0'*64),None),
        ('unlisted_endpoint',None,request_for(endpoint=alternate.address+'/v1/chat/completions')),
        ('not_exact_literal_loopback',policy_for(project,doc,source_id,endpoints=[f'http://localhost:{primary.server_address[1]}/v1/chat/completions']),request_for(endpoint=f'http://localhost:{primary.server_address[1]}/v1/chat/completions')),
        ('denied_scope',policy_for(project,doc,source_id,scopes=['note']),None),
        ('unselected_source',None,request_for(sections=[{'kind':'source','source_id':unselected_id,'first_line':1,'last_line':2}])),
        ('raw_source_injection',None,request_for(sections=[{'kind':'source','source_id':source_id,'first_line':2,'last_line':2,'text':'hidden raw source'}])),
        ('sensitive_path',None,request_for(sections=[{'kind':'note','text':'Private local path /home/fake_private_user/chip/internal.sv'}])),
        ('sensitive_token',None,request_for(sections=[{'kind':'note','text':'api_key=sk-fixture-not-real-1234567890'}])),
    ):plan(name,pv,rv,ok=False)
    secret_project,secret_source,secret_doc,secret_id,_=create_project('sensitive',True)
    plan('selected_source_secret',policy_for(secret_project,secret_doc,secret_id),request_for(sections=[{'kind':'source','source_id':secret_id,'first_line':3,'last_line':3}]),root=secret_project,ok=False)
    # Exact local plan source bytes/nonce are independently revalidated.
    for name,mutate in (
        ('policy_changed','policy'),('request_changed','request'),('body_changed','body'),('source_changed','source'),('wrong_digest','digest'),
    ):
        policy,request,session,d,_=plan(name);before=counts();saved=rtl.read_bytes()
        try:
            if mutate=='policy':policy.write_bytes(policy.read_bytes()+b'\n')
            if mutate=='request':request.write_bytes(request.read_bytes()+b'\n')
            if mutate=='source':rtl.write_bytes(saved+b'// external change\n')
            if mutate=='body':(session/'request.body').write_bytes((session/'request.body').read_bytes().replace(b'4721',b'4722'))
            send(name,session,d['plan_sha256']if mutate!='digest'else'0'*64,ok=False);unchanged(before)
        finally:
            if mutate=='source':rtl.write_bytes(saved)
    # A matching approval is consumed even if the subsequently verified
    # body has drifted. Restoring the old bytes may permit local verification
    # of its refusal audit, but must NEVER resurrect the approved send.
    _,_,session,d,body=plan('tampered_approval_single_use');before=counts();artifact=session/'request.body'
    artifact.write_bytes(body+b' ')
    refusal=send('tampered_approval_single_use',session,d['plan_sha256'],ok=False)
    assert refusal['status']=='REJECTED' and not refusal['network_attempted'] and refusal['attempts']==0
    assert json.loads((session/'decision.json').read_text())['action']=='SEND'
    assert json.loads((session/'audit.json').read_text())['status']=='REJECTED'
    artifact.write_bytes(body);assert verify('tampered_approval_single_use',session)['session_state']=='REJECTED'
    send('tampered_approval_repaired_replay',session,d['plan_sha256'],ok=False);unchanged(before)
    # Cancel must remain possible with a sealed valid plan and absent or
    # altered payload. Local verify still requires exact original body.
    for mutation in ('altered','missing'):
        _,_,session,d,body=plan('cancel_body_'+mutation);before=counts();artifact=session/'request.body'
        if mutation=='altered':artifact.write_bytes(body+b' ')
        else:artifact.unlink()
        c=obj(run('ai','cancel',session,label='cancel_body_'+mutation))
        assert c['status']=='CANCELLED' and c['network_attempted']is False
        run('ai','verify',session,label='cancel_body_'+mutation+'_invalid_proof',ok=False)
        artifact.write_bytes(body);assert verify('cancel_body_'+mutation,session)['session_state']=='CANCELLED'
        send('cancel_body_'+mutation+'_replay',session,d['plan_sha256'],ok=False);unchanged(before)
    # Wrong digest does not consume any approval and must not send even
    # if a body is concurrently damaged. A later reviewed digest is
    # allowed to run only after the exact original payload is restored.
    _,_,session,d,body=plan('wrong_digest_not_consumed');before=counts();artifact=session/'request.body';artifact.write_bytes(body+b' ')
    send('wrong_digest_not_consumed',session,'0'*64,ok=False);assert not(session/'decision.json').exists();unchanged(before)
    artifact.write_bytes(body);receipt=send('correct_digest_after_wrong',session,d['plan_sha256']);assert receipt['status']=='RECEIVED'
    one_connection(before,'/v1/chat/completions',body)
    for path in ('/redirect','/fail','/slow','/oversize','/bad-json','/bad-status','/chunked'):
        name=path[1:];p=policy_for(project,doc,source_id,path,timeout_ms=300 if path=='/slow'else 2500,max_response_bytes=1024 if path=='/oversize'else 4096)
        # An alternative explicit allowlisted endpoint exists, but the
        # approval binds only the exact chosen endpoint. Failure/redirect
        # cannot choose another model or endpoint without a new preview.
        p['endpoints'].append(alternate.address+'/fallback')
        _,_,session,d,body=plan(name,p,request_for(path));before=counts();start=time.monotonic();receipt=send(name,session,d['plan_sha256'],ok=path=='/chunked');elapsed=time.monotonic()-start
        one_connection(before,path,body);assert receipt['attempts']==1 and receipt['network_attempted']is True
        if path=='/chunked':assert receipt['status']=='RECEIVED' and receipt['model_verified']is False
        else:assert receipt['status']!='RECEIVED' and not receipt.get('model_verified',False)
        if path=='/slow':assert elapsed<5,elapsed
        assert alternate.counts()==(0,0),alternate.counts()
        verify(name,session)
    # Actual in-flight cancellation after the endpoint receives the approved
    # bytes. Repeat with a damaged session body: cancellation safety may not
    # depend on a mutable artifact which can disappear/change during I/O.
    for name,mutate in (('cancel_inflight',False),('cancel_inflight_body_changed',True)):
        primary.release.clear();p=policy_for(project,doc,source_id,'/hold',timeout_ms=9000)
        _,_,session,d,body=plan(name,p,request_for('/hold'));before=counts()
        command=[str(cli),'ai','send',str(session),'--approve',d['plan_sha256']]
        active=subprocess.Popen(command,cwd=work,text=True,stdout=subprocess.PIPE,stderr=subprocess.PIPE,env=env)
        artifact=session/'request.body'
        try:
            deadline=time.monotonic()+5
            while primary.counts()[1]==before[0][1]and time.monotonic()<deadline:time.sleep(.01)
            one_connection(before,'/hold',body)
            if mutate:artifact.unlink()
            c=obj(run('ai','cancel',session,label=name+'_mark'));assert c['status']=='CANCEL_REQUESTED' and c['network_attempted'] is None
            stdout,stderr=active.communicate(timeout=8);put(evidence/(name+'_send.log'),f'EXIT: {active.returncode}\n'+stdout+'\n'+stderr)
            receipt=json.loads(stdout);assert active.returncode!=0 and receipt['status']=='CANCELLED_AFTER_SEND' and receipt['network_attempted'] and receipt['request_body_sent'] and receipt['attempts']==1
            assert receipt['body_bytes_sent']==len(body) and receipt['request_sha256']==sha(body)
            if mutate:
                run('ai','verify',session,label=name+'_invalid_proof',ok=False);artifact.write_bytes(body)
            assert verify(name,session)['session_state']=='CANCELLED_AFTER_SEND'
            one_connection(before,'/hold',body)
        finally:
            primary.release.set()
            if active.poll()is None:active.kill();active.communicate()
    capture('final')
    if args.ui_test:
        # Fresh descriptor; shared real TCP recorder remains running across
        # the actual Qt interactions. Counter JSON contains only counts.
        policy,request,send_session=setup('gui');cancel_session=work/'gui-cancel-session';counter=work/'gui-counter.json'
        primary.counter=counter
        with primary.lock:primary.persist_counter()
        base=counts();descriptor=work/'gui-fixture.json'
        dump(descriptor,{'project':str(project),'policy':str(policy),'request':str(request),'send_session':str(send_session),'cancel_session':str(cancel_session),'counter':str(counter),
            'baseline_connections':base[0][0],'baseline_requests':base[0][1],'endpoint':primary.address+'/v1/chat/completions','model':'fixture-model'})
        gui=subprocess.run([str(args.ui_test.resolve()),str(cli),str(descriptor)],cwd=work,text=True,capture_output=True,timeout=180,env=dict(env,QT_QPA_PLATFORM='offscreen'))
        put(evidence/'gui_actual.log',f'EXIT: {gui.returncode}\n'+gui.stdout+'\n'+gui.stderr);assert gui.returncode==0,(gui.returncode,gui.stdout,gui.stderr)
        wire=(send_session/'request.body').read_bytes();one_connection(base,'/v1/chat/completions',wire)
        sent=json.loads((send_session/'audit.json').read_text());cancelled=json.loads((cancel_session/'audit.json').read_text())
        assert sent['status']=='RECEIVED' and sent['model_verified']is False and sent['request_sha256']==sha(wire)
        assert cancelled['status']=='CANCELLED' and cancelled['network_attempted']is False
        capture('ui-final')
    assert alternate.counts()==(0,0)
print('M01 actual loopback socket/privacy/approval/cancel/exact SHA/redirect/proxy/bounds tests PASS; fixture service only')
