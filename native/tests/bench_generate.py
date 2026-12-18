"""Compare whole CLI invocations with fresh output directories on the same disk."""
import argparse
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("native", type=Path)
    parser.add_argument("--runs", type=int, default=7)
    parser.add_argument("--sizes", type=int, nargs="+", default=[10, 100, 1000, 5000, 10000])
    args = parser.parse_args()
    if args.runs < 1 or min(args.sizes) < 1:
        parser.error("sizes and runs must be positive")
    root = Path(__file__).resolve().parents[2]
    commands = [[sys.executable, root / "gen_sv_ut.py"], [args.native.resolve()]]
    print("ports,python_ms,native_ms,speedup,sv_bytes")
    with tempfile.TemporaryDirectory() as tmp:
        rtl = Path(tmp) / "bench.sv"
        for n in args.sizes:
            ports = ",".join(f"{'input' if i % 2 else 'output'} logic [31:0] p{i}" for i in range(n))
            rtl.write_text(f"module bench(input clk,rst_n,{ports}); endmodule", encoding="utf8")
            samples = [[], []]
            size = None
            for i in range(args.runs + 1):
                for k in (i % 2, 1 - i % 2):
                    with tempfile.TemporaryDirectory(dir=tmp) as folder:
                        out = Path(folder) / "ut"
                        cmd = [*commands[k], "-f", rtl, "-m", "bench", "-o", out]
                        start = time.perf_counter()
                        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)
                        elapsed = (time.perf_counter() - start) * 1000
                        if i:
                            samples[k].append(elapsed)
                        actual = sum(p.stat().st_size for p in out.rglob("*.sv"))
                        if not actual or (size is not None and size != actual):
                            raise RuntimeError("SV output sizes differ or are empty")
                        size = actual
            python, native = map(statistics.median, samples)
            print(f"{n},{python:.2f},{native:.2f},{python/native:.2f},{size}", flush=True)


if __name__ == "__main__":
    main()
