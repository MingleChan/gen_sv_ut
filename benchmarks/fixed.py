"""Check the generated pipe example's configured latency against its RTL."""
import argparse
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from examples.build import build


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('-n', type=int, default=100000)
    n = parser.parse_args().n
    if n < 1:
        parser.error('n must be positive')
    with tempfile.TemporaryDirectory() as tmp:
        dest = Path(tmp)/'ut'
        build('pipe', dest)
        proto = (dest/'tb/env/dut_protocol.sv').read_text(encoding='utf8')
        delay = int(re.search(r'"default",\s*0,\s*\x27\{(\d+)\}', proto)[1])
        if delay != 2:
            raise ValueError(f'expected two pipeline stages, got {delay}')
        subprocess.run(['iverilog','-g2012','-s','tb',f'-Ptb.LAT={delay}',
                        '-o','sim.vvp',ROOT/'examples/pipe.sv',ROOT/'benchmarks/fixed_tb.sv'],
                       cwd=tmp,check=True)
        subprocess.run(['vvp','sim.vvp',f'+N={n}'],cwd=tmp,check=True,timeout=120)


if __name__ == '__main__':
    main()
