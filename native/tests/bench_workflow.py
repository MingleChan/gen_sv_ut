"""Linux paired GUI workflow benchmark. Run both builds on one X11 display."""
import argparse
import os
from pathlib import Path
import re
from statistics import median
import subprocess
import sys
import tempfile
import time


def measure(build, config):
    rtl = Path(__file__).resolve().parents[2] / "examples/increment.sv"
    command = [build / "layout_test", build / "gen_sv_ut", rtl, "--measure"]
    env = {**os.environ, "XDG_CONFIG_HOME": str(config)}
    env.pop("SVUT_CAPTURE_DIR", None)
    with tempfile.TemporaryFile() as log:
        start = time.perf_counter_ns()
        with subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT, env=env) as child:
            _, status, usage = os.wait4(child.pid, 0)
            elapsed = time.perf_counter_ns() - start
            child.returncode = os.waitstatus_to_exitcode(status)
        log.seek(0)
        out = log.read()
        match = re.search(rb"^FLOW_NS (\d+) (\d+) (\d+) (\d+) (\d+)$", out, re.M)
        if child.returncode or not match:
            raise RuntimeError(out[-1500:])
    stages = [int(value) / 1e6 for value in match.groups()]
    return [*stages, elapsed / 1e6, (usage.ru_utime + usage.ru_stime) * 1000, usage.ru_maxrss / 1024]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", nargs=2, type=Path)
    parser.add_argument("--pairs", type=int, default=11)
    args = parser.parse_args()
    if sys.platform != "linux" or args.pairs < 1:
        parser.error("Requires Linux and a positive pair count")
    print("pair build open_ms pages_ms draft_ms review_ms apply_ms total_ms cpu_ms peak_MiB")
    records = [[], []]
    for pair in range(args.pairs + 1):
        for i in (pair % 2, 1 - pair % 2):
            with tempfile.TemporaryDirectory() as config:
                values = measure(args.build[i].resolve(), config)
            if pair:
                records[i].append(values)
                print(pair, i, *(f"{v:.3f}" for v in values), flush=True)
    for i, rows in enumerate(records):
        print("median", i, *(f"{median(col):.3f}" for col in zip(*rows)))


if __name__ == "__main__":
    main()
