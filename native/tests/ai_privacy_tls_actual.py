"""Actual opt-in HTTPS loopback TLS fixture, no external DNS or model.
Independent local server certs, genuine TLS peer/host validation, exact
approved body bytes, no proxy/redirect fallback; wrong trust/host tests
require physical TCP connection but zero HTTP request body received.
"""
import argparse
import contextlib
import copy
import hashlib
import http.server
import json
import os
from pathlib import Path
import shutil
import secrets
import socketserver
import ssl
import subprocess
import tempfile
import threading
import time

p=argparse.ArgumentParser(description=__doc__);p.add_argument('cli',type=Path);p.add_argument('--evidence',type=Path,required=True);args=p.parse_args()
cli=args.cli.resolve();args.evidence.mkdir(parents=True,exist_ok=True);evidence=Path(tempfile.mkdtemp(prefix='m01-tls-',dir=args.evidence.resolve()));work=evidence/'work';work.mkdir();openssl=shutil.which('openssl');assert openssl

def sha(v):return hashlib.sha256(v).hexdigest()
def dump(path,obj):path.write_text(json.dumps(obj,indent=2)+'\n',encoding='utf-8')
def put(path,text):path.write_text(text,encoding='utf-8')
def opens(*args,label):
    r=subprocess.run([openssl,*map(str,args)],cwd=work,capture_output=True,text=True,timeout=30);put(evidence/(label+'.log'),r.stdout+r.stderr);assert r.returncode==0,(label,r.stderr)
def ca(name):
    key=work/(name+'.key');cert=work/(name+'.pem');opens('req','-x509','-newkey','rsa:2048','-nodes','-keyout',key,'-out',cert,'-days','1','-subj','/CN=SVUT Local Test '+name,label=name+'_generate_ca');return key,cert
root_key,root_cert=ca('trusted_fixture_ca');_,wrong_cert=ca('wrong_fixture_ca')
def certificate(name,san):
    key=work/(name+'.key');csr=work/(name+'.csr');cert=work/(name+'.pem');ext=work/(name+'.ext');put(ext,'subjectAltName='+san+'\nextendedKeyUsage=serverAuth\nbasicConstraints=CA:FALSE\n')
    opens('req','-new','-newkey','rsa:2048','-nodes','-keyout',key,'-out',csr,'-subj','/CN=SVUT Local Fixture',label=name+'_csr')
    opens('x509','-req','-in',csr,'-CA',root_cert,'-CAkey',root_key,'-CAcreateserial','-out',cert,'-days','1','-extfile',ext,label=name+'_cert');return key,cert
valid=certificate('ip_valid','IP:127.0.0.1');wrong_host=certificate('wrong_host','DNS:fixture-wrong.invalid')

class Server(http.server.ThreadingHTTPServer):
    daemon_threads=True
    def __init__(self,cert):
        self.context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);self.context.minimum_version=ssl.TLSVersion.TLSv1_2;self.context.load_cert_chain(str(cert[1]),str(cert[0]));self.lock=threading.Lock();self.connections=0;self.requests=[];self.redirect='';self.release=threading.Event();super().__init__(('127.0.0.1',0),Handler)
    @property
    def address(self):return f'https://127.0.0.1:{self.server_address[1]}'
    def get_request(self):
        raw,peer=socketserver.TCPServer.get_request(self)
        with self.lock:self.connections+=1
        raw.settimeout(4)
        try:return self.context.wrap_socket(raw,server_side=True),peer
        except (OSError,ssl.SSLError):raw.close();raise
    def count(self):
        with self.lock:return self.connections,len(self.requests)
class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version='HTTP/1.1'
    def log_message(self,*args):pass
    def do_POST(self):
        body=self.rfile.read(int(self.headers['Content-Length']));record={'path':self.path,'body':body,'host':self.headers.get('Host'),'authorization':self.headers.get('Authorization')}
        with self.server.lock:self.server.requests.append(record)
        if self.path=='/hold':self.server.release.wait(10)
        reply=b'{"choices":[{"message":{"content":"TLS FIXTURE ONLY"}}]}'
        if self.path in ('/echo_raw','/echo_escaped_value','/echo_escaped_key'):
            # Echo the ACTUAL received authorization, not a constant response.
            # ASCII bearer characters may be encoded as JSON Unicode escapes.
            authorization=record['authorization'];assert authorization and authorization.startswith('Bearer ')
            token=authorization[len('Bearer '):]
            escaped=''.join(f'\\u{ord(c):04x}'for c in token)
            if self.path=='/echo_raw':
                reply=json.dumps({'choices':[{'message':{'content':'Unexpected echo: '+token}}]}).encode()
                assert token.encode()in reply
            elif self.path=='/echo_escaped_value':
                reply=('{"choices":[{"message":{"content":"Unexpected echo: '+escaped+'"}}]}').encode()
                assert token.encode()not in reply and token in json.loads(reply)['choices'][0]['message']['content']
            else:
                reply=('{"choices":[{"message":{"content":"TLS fixture"}}],"metadata":{"'+escaped+'":true}}').encode()
                assert token.encode()not in reply and token in json.loads(reply)['metadata']
        self.send_response(302 if self.path=='/redirect'else 200);self.send_header('Content-Type','application/json');self.send_header('Content-Length',str(len(reply)));self.send_header('Connection','close')
        if self.path=='/redirect':self.send_header('Location',self.server.redirect)
        try:self.end_headers();self.wfile.write(reply)
        except (ConnectionResetError,BrokenPipeError,ssl.SSLError):pass
        self.close_connection=True
@contextlib.contextmanager
def listener(cert):
    server=Server(cert);t=threading.Thread(target=server.serve_forever,daemon=True);t.start()
    try:yield server
    finally:server.release.set();server.shutdown();server.server_close();t.join(3)
with listener(valid)as first,listener(valid)as second,listener(wrong_host)as wrong:
    first.redirect=second.address+'/stolen';env=dict(os.environ)
    for k in ('HTTP_PROXY','HTTPS_PROXY','ALL_PROXY','http_proxy','https_proxy','all_proxy'):env[k]=second.address
    env['NO_PROXY']=env['no_proxy']=''
    def run(*argv,label,ok=True,stdin=None):
        cmd=[str(cli),*map(str,argv)];r=subprocess.run(cmd,cwd=work,env=env,input=stdin,text=True,capture_output=True,timeout=20)
        # Do not persist the ephemeral fixture credential in logs or argv,
        # even if a faulty candidate leaks it into its subprocess output.
        if stdin:
            credential=stdin.rstrip('\n');escaped=''.join(f'\\u{ord(c):04x}'for c in credential)
            if credential in r.stdout or credential in r.stderr or escaped in r.stdout or escaped in r.stderr:
                put(evidence/(label+'.log'),'FAIL: subprocess echoed ephemeral authorization; raw output suppressed.\n')
                raise AssertionError('subprocess unexpectedly echoed ephemeral authorization')
        put(evidence/(label+'.log'),repr(cmd)+'\nEXIT: '+str(r.returncode)+'\n'+r.stdout+'\n'+r.stderr)
        assert (r.returncode==0)==ok,(label,r.returncode,r.stdout,r.stderr);return json.loads(r.stdout)
    capabilities=run('ai','capabilities',label='capabilities');assert capabilities['https']=='optional_system_https_runtime',capabilities
    rtl=work/'dut.sv';put(rtl,'module tls_fixture(input logic clk,rst_n,input logic a,output logic y); assign y=a; endmodule\n');project=work/'project'
    doc=run('project-ir','create',rtl,project,'--clk','clk','--rst','rst_n',label='canonical_project')
    def allcounts():return first.count(),second.count(),wrong.count()
    def prepare(name,server,ca,route='/ok',auth='none'):
        policy=work/(name+'-policy.json');request=work/(name+'-request.json');session=work/(name+'-session');url=server.address+route
        dump(policy,{'schema':'svut.ai.privacy.v1','project_id':doc['project_id'],'project_root_sha256':sha(project.resolve().as_posix().encode()),'mode':'https','endpoints':[url,second.address+'/fallback'],'models':['tls-fixture'],'scopes':['note'],'source_ids':[],'service_label':'fixture','timeout_ms':5000,'max_request_bytes':65536,'max_response_bytes':4096,'tls_ca_file':str(ca),'tls_ca_sha256':sha(ca.read_bytes()),'authorization':auth})
        dump(request,{'schema':'svut.ai.request.v1','endpoint':url,'model':'tls-fixture','purpose':'diagnosis','sections':[{'kind':'note','text':'Explicit reviewed TLS fixture payload'}]})
        before=allcounts();result=run('ai','plan',project,'--policy',policy,'--request',request,'--session',session,label=name+'_preview');assert result['status']=='WAIT_APPROVAL' and allcounts()==before
        body=(session/'request.body').read_bytes();assert result['request_sha256']==sha(body) and result['request_body'].encode()==body and (session/'tls-ca.pem').read_bytes()==ca.read_bytes();return session,result,body
    def actual(name,session,plan,ok=True,token=None):
        cmd=['ai','send',session,'--approve',plan['plan_sha256']];stdin=None
        if token is not None:cmd+=['--token-stdin'];stdin=token+'\n'
        return run(*cmd,label=name+'_send',ok=ok,stdin=stdin)
    session,plan,body=prepare('peer_and_hostname_ok',first,root_cert);result=actual('peer_and_hostname_ok',session,plan)
    assert result['status']=='RECEIVED' and result['service_label']=='fixture' and result['model_verified']is False and result['request_body_sent']is True
    assert first.count()==(1,1)and second.count()==(0,0)and wrong.count()==(0,0);assert first.requests[-1]['body']==body and first.requests[-1]['path']=='/ok'
    # Wrong certificate trust and wrong host must fail before HTTP payload.
    session,plan,_=prepare('wrong_ca',first,wrong_cert);r=actual('wrong_ca',session,plan,ok=False);assert r['status']!='RECEIVED' and not r['request_body_sent'] and r['network_attempted']is True and first.count()==(2,1)
    session,plan,_=prepare('wrong_hostname',wrong,root_cert);r=actual('wrong_hostname',session,plan,ok=False);assert r['status']!='RECEIVED' and not r['request_body_sent'] and r['network_attempted']is True and wrong.count()==(1,0)
    session,plan,body=prepare('https_redirect',first,root_cert,route='/redirect');r=actual('https_redirect',session,plan,ok=False);assert r['status']=='HTTP_ERROR' and r['http_status']==302 and first.count()==(3,2)and second.count()==(0,0)and first.requests[-1]['body']==body
    # An exact approved CA byte snapshot is local only and checked against
    # both original policy and actual private copy before any new TCP.
    session,plan,_=prepare('trust_changed',first,root_cert);before=allcounts();saved=root_cert.read_bytes()
    try:root_cert.write_bytes(saved+b'\n');r=actual('trust_changed',session,plan,ok=False);assert not r['network_attempted'] and allcounts()==before
    finally:root_cert.write_bytes(saved)
    session,plan,_=prepare('private_ca_tamper',first,root_cert);before=allcounts();copy_ca=session/'tls-ca.pem';copy_ca.chmod(0o600);copy_ca.write_bytes(copy_ca.read_bytes()+b'\n');r=actual('private_ca_tamper',session,plan,ok=False);assert not r['network_attempted'] and allcounts()==before
    # Restoring a compromised trust snapshot cannot resurrect a consumed
    # send authorization. Explicit cancel remains available even if the
    # same snapshot no longer exists, including while a real TLS upload
    # has completed and the service is still holding its response.
    assert json.loads((session/'decision.json').read_text())['action']=='SEND'
    assert json.loads((session/'audit.json').read_text())['status']=='REJECTED'
    copy_ca.write_bytes(root_cert.read_bytes())
    r=actual('private_ca_repaired_replay',session,plan,ok=False);assert not r['network_attempted'] and allcounts()==before
    assert run('ai','verify',session,label='private_ca_repaired_verify')['session_state']=='REJECTED'
    session,plan,_=prepare('cancel_missing_ca',first,root_cert);before=allcounts();copy_ca=session/'tls-ca.pem';copy_ca.unlink()
    r=run('ai','cancel',session,label='cancel_missing_ca_action');assert r['status']=='CANCELLED' and not r['network_attempted']
    run('ai','verify',session,label='cancel_missing_ca_invalid_proof',ok=False)
    copy_ca.write_bytes(root_cert.read_bytes());assert run('ai','verify',session,label='cancel_missing_ca_verify')['session_state']=='CANCELLED'
    r=actual('cancel_missing_ca_replay',session,plan,ok=False);assert not r['network_attempted'] and allcounts()==before
    session,plan,approved=prepare('cancel_tls_inflight_mutated_ca',first,root_cert,route='/hold');before=allcounts();copy_ca=session/'tls-ca.pem'
    first.release.clear();command=[str(cli),'ai','send',str(session),'--approve',plan['plan_sha256']]
    active=subprocess.Popen(command,cwd=work,text=True,stdout=subprocess.PIPE,stderr=subprocess.PIPE,env=env)
    try:
        deadline=time.monotonic()+4
        while first.count()[1]==before[0][1] and time.monotonic()<deadline:time.sleep(.01)
        assert first.count()==(before[0][0]+1,before[0][1]+1) and first.requests[-1]['body']==approved
        copy_ca.unlink()
        r=run('ai','cancel',session,label='cancel_tls_inflight_mutated_ca_action')
        assert r['status']=='CANCEL_REQUESTED' and r['network_attempted']is None
        stdout,stderr=active.communicate(timeout=8);put(evidence/'cancel_tls_inflight_mutated_ca.log',f'EXIT: {active.returncode}\n'+stdout+'\n'+stderr)
        r=json.loads(stdout);assert active.returncode!=0 and r['status']=='CANCELLED_AFTER_SEND' and r['network_attempted'] and r['request_body_sent'] and r['attempts']==1
        assert r['request_sha256']==sha(approved) and r['body_bytes_sent']==len(approved)
        copy_ca.write_bytes(root_cert.read_bytes());assert run('ai','verify',session,label='cancel_tls_inflight_mutated_ca_verify')['session_state']=='CANCELLED_AFTER_SEND'
        assert first.count()==(before[0][0]+1,before[0][1]+1) and allcounts()[1:]==before[1:]
    finally:
        first.release.set()
        if active.poll()is None:active.kill();active.communicate()
    token='fixture-ephemeral-not-real-credential';session,plan,body=prepare('ephemeral_header',first,root_cert,auth='ephemeral_bearer');assert plan['headers']['Authorization']=='Bearer [masked, ephemeral input only]'
    r=actual('ephemeral_header',session,plan,token=token);assert r['status']=='RECEIVED' and first.requests[-1]['authorization']=='Bearer '+token and first.requests[-1]['body']==body
    for f in session.rglob('*'):
        if f.is_file():assert token.encode()not in f.read_bytes(),f
    # The service is untrusted: even a syntactically valid text-only
    # JSON reply must not write the transient bearer back into a file/UI.
    # Exercise literal echo, decoded string, and decoded key separately.
    for route in ('/echo_raw','/echo_escaped_value','/echo_escaped_key'):
        name=route[1:];token='fixture/ephemeral-'+secrets.token_hex(18);escaped=''.join(f'\\u{ord(c):04x}'for c in token)
        session,plan,body=prepare(name,first,root_cert,route=route,auth='ephemeral_bearer');before=allcounts()
        r=actual(name,session,plan,ok=False,token=token)
        assert first.count()==(before[0][0]+1,before[0][1]+1) and allcounts()[1:]==before[1:]
        assert first.requests[-1]['authorization']=='Bearer '+token and first.requests[-1]['body']==body
        assert r['status']=='RESPONSE_INVALID'and r['network_attempted']is True and r['request_body_sent']is True and r['attempts']==1
        assert r['response_bytes']==0 and r['response_sha256']=='' and r['model_verified']is False
        assert not(session/'response.json').exists()
        assert run('ai','verify',session,label=name+'_verify')['session_state']=='RESPONSE_INVALID'
        before_replay=allcounts();retry=actual(name+'_replay',session,plan,ok=False,token=token);assert not retry['network_attempted'] and allcounts()==before_replay
        for f in session.rglob('*'):
            if f.is_file():
                raw=f.read_bytes();assert token.encode()not in raw and escaped.encode()not in raw,f
    assert second.count()==(0,0)
    # Preserve proof without storing any bearer credential in logs/artifacts.
    dump(evidence/'tls_transport_summary.json',{'trusted_connections':first.count(),'redirect_proxy_connections':second.count(),'wrong_host_connections':wrong.count(),'service':'fixture_only','model_verified':False,'verified_body_sha256':sha(body)})
print('M01 actual local TLS trust, hostname, exact body, redirects/proxy refusal and ephemeral auth PASS; no remote vendor model')
