"""Real canonical parameter re-elaboration through actual core API."""
import pathlib,json,hashlib,subprocess,sys,tempfile
cli,probe=map(lambda p:pathlib.Path(p).resolve(),sys.argv[1:3])
def invoke(*argv,ok=True):
 p=subprocess.run(list(map(str,argv)),capture_output=True,text=True,timeout=90);assert (p.returncode==0)==ok,(argv,p.stdout[-2000:],p.stderr[-4000:]);return p
with tempfile.TemporaryDirectory(prefix='E07-variant-中文 ')as tmp:
 root=pathlib.Path(tmp);src=root/'param.sv';base=root/'base';
 src.write_text('module param_test #(parameter W=8, DEPTH=2, PIPE=1) (input logic clk,rst_n,input logic [W-1:0] a,output logic [W-1:0] y,output logic [DEPTH-1:0] shape); assign y=a; assign shape=\'0; endmodule\n')
 invoke(cli,'project-ir','create',src,base,'--clk','clk','--rst','rst_n')
 old={str(p.relative_to(base)):hashlib.sha256(p.read_bytes()).hexdigest()for p in base.rglob('*')if p.is_file()}; ids=[]
 for i,(w,d,p) in enumerate(((8,2,1),(33,1,0))):
  out=root/f'variant-{i}';invoke(probe,base,out,str(i+1)*32,f'W={w}',f'DEPTH={d}',f'PIPE={p}');j=json.loads((out/'svut.project.json').read_text());
  widths={r['name']:r['width']['bits']for r in j['ports']};assert widths['a']==widths['y']==w and widths['shape']==d,widths
  active=next(r for r in j['parameter_sets']if r['id']==j['dut']['parameter_set_id']);assert {k:str(active['values'][k])for k in ('W','DEPTH','PIPE')}==dict(W=str(w),DEPTH=str(d),PIPE=str(p)),active
  ids.append((j['project_id'],j['dut']['parameter_set_id'],j['dut']['compile_identity']));assert (out/'rtl/rtl.f').exists()
 assert all(a!=b for a,b in zip(*ids)),ids
 assert old=={str(p.relative_to(base)):hashlib.sha256(p.read_bytes()).hexdigest()for p in base.rglob('*')if p.is_file()}
 blocked=root/'blocked';invoke(probe,base,blocked,'3'*32,'MISSING=9',ok=False);assert not blocked.exists()
 print('E07 actual independent parameter variant W8/W33, DEPTH1/PIPE0, IDs and protected base PASS')
