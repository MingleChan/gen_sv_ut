"""Linux X11 paired console benchmark with simulated make output, no EDA."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
from statistics import median
import subprocess
import tempfile


def sample(exe, env, folder):
    for name in ("start", "stop"):
        (folder / name).unlink(missing_ok=True)
    result = subprocess.run([exe], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=40, check=True)
    # The built-in report target checks the final marker and the block cap.
    report = re.search(rb"30000 lines, elapsed ms (\d+) blocks (\d+)", result.stdout)
    if not report or not 0 < int(report[2]) <= 5000:
        raise RuntimeError(result.stdout[-2000:])
    duration = int((folder / "stop").read_text()) - int((folder / "start").read_text())
    if duration <= 0:
        raise ValueError("Invalid all-to-comp interval")
    return duration / 1e6, int(report[1])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, nargs=2)
    parser.add_argument("--pairs", type=int, default=16)
    args = parser.parse_args()
    make = shutil.which("make")
    if not make or args.pairs < 1:
        parser.error("Requires GNU make and a positive pair count")
    programs = [path.resolve() / "simulation_gui_test" for path in args.build]
    for exe in programs:
        print(exe, hashlib.sha256(exe.read_bytes()).hexdigest())
    print("pair build all_to_comp_ms report_ms")
    records = [[], []]
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        wrapper = folder / "make"
        wrapper.write_text('''#!/bin/sh
set -e
case "$1" in
    all) date +%s%N > "$BENCH_DIR/start"
         awk 'BEGIN { for (i=0;i<30000;i++) print "output",i }' ;;
    comp) date +%s%N > "$BENCH_DIR/stop" ;;
esac
exec "$REAL_MAKE" "$@"
''')
        wrapper.chmod(0o700)
        env = dict(os.environ, BENCH_DIR=tmp, REAL_MAKE=make, PATH=tmp + os.pathsep + os.environ["PATH"],
                   XDG_CONFIG_HOME=tmp)
        env.pop("SVUT_G3_SHOTS", None)
        for pair in range(args.pairs + 1):
            for i in (pair % 2, 1 - pair % 2):
                values = sample(programs[i], env, folder)
                if pair:
                    print(pair, i, *values, flush=True)
                    records[i].append(values)
    for i, rows in enumerate(records):
        print("median", i, *map(median, zip(*rows)))


if __name__ == "__main__":
    main()
