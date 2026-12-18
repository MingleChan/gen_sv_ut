"""Linux CLI elapsed time and peak process RSS, using one 10k-port input."""
import argparse
import os
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile
import time


def measure(command):
    # wait4 reports this child's peak in KiB. RUSAGE_CHILDREN would carry
    # previous samples' maxima over to the other implementation.
    start = time.perf_counter()
    with subprocess.Popen(command, stdout=subprocess.DEVNULL) as p:
        _, status, usage = os.wait4(p.pid, 0)
        elapsed = time.perf_counter() - start
        p.returncode = os.waitstatus_to_exitcode(status)
        if p.returncode:
            raise subprocess.CalledProcessError(p.returncode, command)
    return elapsed * 1000, usage.ru_maxrss / 1024


def snapshot(project):
    return {p.relative_to(project): (p.stat().st_size, p.stat().st_mtime_ns)
            for p in project.rglob("*") if p.is_file()}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("exe", type=Path)
    parser.add_argument("--runs", type=int, default=7)
    parser.add_argument("--ports", type=int, default=10000)
    args = parser.parse_args()
    if args.ports < 1 or args.runs < 1 or sys.platform != "linux":
        parser.error("Requires Linux, positive --ports and --runs")
    root = Path(__file__).resolve().parents[2]
    commands = [[sys.executable, root / "gen_sv_ut.py"], [args.exe.resolve()]]
    with tempfile.TemporaryDirectory() as d:
        rtl = Path(d) / "bench.sv"
        ports = ",".join(f"{'input' if i % 2 else 'output'} logic [31:0] p{i}" for i in range(args.ports))
        rtl.write_text(f"module bench(input clk,rst_n,{ports}); endmodule", encoding="utf8")
        samples = {(k, mode): [] for k in (0, 1) for mode in ("create", "update")}
        reference = None
        for i in range(args.runs + 1):
            for k in (i % 2, 1 - i % 2):
                with tempfile.TemporaryDirectory(dir=d) as folder:
                    project = Path(folder) / "ut"
                    cmd = [*commands[k], "-f", rtl, "-o", project]
                    create = measure(cmd)
                    before = snapshot(project)
                    sizes = {p: size for p, (size, _) in before.items() if p.suffix == ".sv"}
                    if not sizes or (reference is not None and reference != sizes):
                        raise ValueError("SV sizes differ")
                    reference = sizes
                    update = measure([*cmd, "--update"])
                    if before != snapshot(project):
                        raise ValueError("Unchanged update rewrote output")
                    if i:
                        samples[k, "create"].append(create)
                        samples[k, "update"].append(update)
    print("language,mode,ports,runs,median_ms,median_peak_MiB")
    for (k, mode), data in samples.items():
        ms, rss = map(statistics.median, zip(*data))
        print(f"{['python','native'][k]},{mode},{args.ports},{args.runs},{ms:.2f},{rss:.2f}")


if __name__ == "__main__":
    main()
