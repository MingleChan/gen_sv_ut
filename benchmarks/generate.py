"""Compare the same generation workload across checkouts, excluding interpreter startup."""
import argparse
import contextlib
import io
import statistics
import sys
import tempfile
import time
import tracemalloc
from pathlib import Path

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument('--runs', type=int, default=5)
    parser.add_argument('--sizes', nargs='+', type=int, default=[10,100,500,1000,5000])
    args = parser.parse_args()
    sys.path.insert(0, str(args.root.resolve()))
    import gen_sv_ut as gen
    print("ports,median_ms,peak_MiB,sv_bytes")
    with tempfile.TemporaryDirectory() as tmp:
        rtl = Path(tmp)/'bench.sv'
        for n in args.sizes:
            ports = ','.join(f"{'input' if i%2 else 'output'} logic [31:0] p{i}" for i in range(n))
            rtl.write_text(f'module bench(input clk,rst_n,{ports}); endmodule')
            times = []
            for i in range(args.runs+2):
                dest = Path(tmp)/f'ut{n}_{i}'
                if i == args.runs+1:
                    tracemalloc.start()
                start = time.perf_counter()
                with contextlib.redirect_stdout(io.StringIO()):
                    if gen.main(['-f',str(rtl),'-m','bench','-o',str(dest)]):
                        raise RuntimeError('generation failed')
                times.append((time.perf_counter()-start)*1000)
            peak = tracemalloc.get_traced_memory()[1]
            tracemalloc.stop()
            size = sum(f.stat().st_size for f in dest.rglob('*.sv'))
            print(f'{n},{statistics.median(times[1:-1]):.2f},{peak/2**20:.2f},{size}',flush=True)

if __name__ == '__main__':
    main()
