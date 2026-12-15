"""Measure parse and elaboration in pyslang. This is not a UVS runtime test."""
import argparse
from contextlib import chdir
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile
import time

import pyslang as sv

def measure():
    start=time.perf_counter()
    driver=sv.driver.Driver()
    driver.addStandardArgs()
    if not (driver.parseCommandLine('slang --timescale 1ns/1ps --top tb_top -f ../rtl/rtl.f -f ../tb/tb.f')
            and driver.processOptions() and driver.parseAllSources()):
        raise ValueError('cannot read sources')
    comp=driver.createCompilation()
    errors=[d.code for d in comp.getAllDiagnostics() if d.isError()]
    if errors:
        raise ValueError(errors[:5])
    return 1000*(time.perf_counter()-start)


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--root',type=Path,default=Path(__file__).resolve().parents[1])
    parser.add_argument('--sizes',type=int,nargs='+',default=[10,100,500,1000])
    args=parser.parse_args()
    print('ports,slang_ms')
    for n in args.sizes:
        with tempfile.TemporaryDirectory(dir=Path.cwd()) as tmp:
            rtl=Path(tmp)/'bench.sv'
            ports=','.join(f"{'input' if i%2 else 'output'} logic [31:0] p{i}" for i in range(n))
            rtl.write_text(f'module bench(input clk,rst_n,{ports}); endmodule')
            dest=rtl.parent/'ut'
            subprocess.run([sys.executable,args.root/'gen_sv_ut.py','-m','bench','-f',rtl,'-o',dest],
                           stdout=subprocess.DEVNULL,check=True)
            # Fix the one baseline type error in the disposable generated copy.
            log=dest/'tb/env/dut_logger.sv'
            log.write_text(log.read_text(encoding='utf8').replace('{num_s, s[i]}','{num_s, s.substr(i, i)}'),encoding='utf8')
            with chdir(dest/'sim'):
                measure()
                print(f'{n},{statistics.median(measure() for _ in range(5)):.2f}',flush=True)


if __name__=='__main__':
    main()
