"""Run real UVS benchmarks in fresh projects on a licensed Linux host."""
import argparse
from pathlib import Path
import re
import subprocess
import sys
import time

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from examples.build import PINS, build


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('dest', type=Path)
    parser.add_argument('-n',type=int,default=100000)
    args=parser.parse_args()
    if args.n<=0:
        parser.error('n must be positive')
    args.dest.mkdir(parents=True)
    for name in PINS:
        out=args.dest/name
        build(name,out)
        sim=out/'sim'
        start=time.perf_counter()
        subprocess.run(['make','comp','MODE=fast','DEFINES=UT_ENABLE_SVA'],cwd=sim,check=True)
        elapsed=time.perf_counter()-start
        for pct in ([0,50,90] if name in ('elastic','fifo') else [0]):
            log=sim/f'run_{pct}.log'
            start=time.perf_counter()
            with log.open('w') as stream:
                result=subprocess.run(['./uvsim','+TC=tc_sanity',f'+TXN_NUM={args.n}',
                    f'+STALL_PCT={pct}',f'+TIMEOUT={args.n*1000+1000000}', '+DRAIN_CYCLES=8192',
                    '-fixed_seed','42'],cwd=sim,stdout=stream,stderr=subprocess.STDOUT)
            runtime=time.perf_counter()-start
            text=log.read_text(errors='replace')
            if result.returncode or len(re.findall(r'\[TB_TOP\] SIMULATION PASS +[|]',text))!=1 or not re.search(
                    rf'\bMATCH: {args.n} \| MISMATCH: 0 ',text):
                raise RuntimeError(f'UVS acceptance failed: {log}')
            print(f'{name} stall={pct}% build={elapsed:.3f}s sim={runtime:.3f}s {args.n/runtime:.1f} txn/s')


if __name__=='__main__':
    main()
