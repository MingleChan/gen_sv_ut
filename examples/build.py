"""Create self-checking UVS examples in a fresh directory."""
import argparse
import subprocess
import sys
from pathlib import Path

HERE=Path(__file__).resolve().parent
PINS = {
    'elastic':'--in-valid in_valid --in-ready in_ready --out-valid out_valid --out-ready out_ready',
    'fifo':'--in-valid push --in-stall full --out-valid valid --out-stall pop_stall',
    'bus':'--in-valid link__valid --in-ready link__ready',
    'pipe':'',
}


def build(name, dest):
    subprocess.run([sys.executable,HERE.parent/'gen_sv_ut.py','-f',HERE/(name+'.sv'),
                    '-m',name,'-o',dest,*PINS[name].split()],check=True,stdout=subprocess.DEVNULL)
    env = dest/'tb/env'
    rm = env/'dut_rm.sv'
    expr = {'elastic':"din + 1'b1",'bus':'link__data'}.get(name,'din')
    code = f"exp_txn.dout = in_txn.{expr};\n        exp_txn.check_dout = 1'b1;"
    marker = '// USER_CODE_BEGIN: rm0'
    rm.write_text(rm.read_text(encoding='utf8').replace(marker,marker+'\n        '+code),encoding='utf8',newline='\n')
    if name == 'pipe':
        proto = env/'dut_protocol.sv'
        proto.write_text(proto.read_text(encoding='utf8').replace("0, '{0}} };","0, '{2}} };"),encoding='utf8',newline='\n')


if __name__ == '__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('name',choices=PINS)
    parser.add_argument('dest',type=Path)
    args=parser.parse_args()
    build(args.name,args.dest)
