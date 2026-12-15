"""Exercise generated handshake predicates on real RTL, without UVS class support."""
import argparse
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

def run(n, stalls, fault):
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        dut = ROOT/'examples/elastic.sv'
        args = ['--in-valid','in_valid','--out-valid','out_valid']
        if stalls:
            args += ['--in-stall','in_stall','--out-stall','out_stall']
            dut = tmp/'elastic.sv'
            dut.write_text((ROOT/'examples/elastic.sv').read_text().replace('in_ready','in_stall')
                .replace('out_ready','out_stall').replace('!out_valid || out_stall','out_valid && out_stall')
                .replace('if (in_stall)','if (!in_stall)'))
        else:
            args += ['--in-ready','in_ready','--out-ready','out_ready']
        subprocess.run([sys.executable, ROOT/'gen_sv_ut.py','-m','elastic','-f',dut,'-o',tmp/'ut',*args],
                       stdout=subprocess.DEVNULL, check=True)
        proto = (tmp/'ut/tb/env/dut_protocol.sv').read_text(encoding='utf8')
        def expr(key):
            return re.search(r'bit '+key+r'\(.*?return (.*?);',proto,re.S)[1].replace('vif.mon_cb.','').replace('advancing(vif)',"1'b1")
        drive = re.search(r'vif.drv_cb.(\w+) <= (.*?);',proto)
        tb = (ROOT/'benchmarks/elastic_tb.sv').read_text()
        tb = tb.replace('ACCEPT',expr('accepting')).replace('RETIRE',expr('retiring'))
        tb = tb.replace('SINK',drive[1]).replace('DRIVE',drive[2])
        if fault == "mismatch":
            tb = tb.replace("din + 1'b1","din + 2'd2")
        if fault == "missing":
            tb = tb.replace("wire give = ", "wire give = 0 && ")
        if fault == "extra":
            tb = tb.replace("wire give = ", "wire give = 1'b1 || ")
        (tmp/'tb.sv').write_text(tb)
        t = time.perf_counter()
        subprocess.run(['iverilog','-g2012','-s','tb','-o','sim.vvp',dut,'tb.sv'],cwd=tmp,check=True)
        compiled = time.perf_counter()
        result = subprocess.run(['vvp','sim.vvp',f'+N={n}'],cwd=tmp,capture_output=True,text=True,timeout=120)
        print(f"stall_pins={stalls} compile={compiled-t:.3f}s run={time.perf_counter()-compiled:.3f}s",result.stdout.strip())
        if fault:
            if not (result.returncode and fault in result.stdout):
                raise RuntimeError(f'missed injected {fault}')
        elif result.returncode or 'PASS' not in result.stdout:
            raise RuntimeError(result.stderr or 'no PASS')

if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('-n',type=int,default=100000)
    n = parser.parse_args().n
    for stalls in [False, True]:
        run(n,stalls,False)
    for fault in ("mismatch","missing","extra"):
        run(100,False,fault)
