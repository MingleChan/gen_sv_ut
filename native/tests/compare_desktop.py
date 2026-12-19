"""Compare two desktop builds on the same X11 display and project."""
import argparse
import hashlib
import json
from pathlib import Path
import re
from statistics import median
import subprocess
import tempfile

from bench_desktop import ROOT, default_gui_cfg


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(builds, count, pairs):
    with tempfile.TemporaryDirectory() as folder:
        project = Path(folder) / "ut"
        subprocess.run([builds[0]/"gen_sv_ut", "-f", ROOT/"examples/increment.sv", "-o", project],
                       check=True, stdout=subprocess.DEVNULL)
        (project/".ut-state.json").unlink()
        names = [f"data_{i}" for i in range(count)]
        dut = dict(module="bench", dut_file="bench.sv", params=[], clk_name="clk", rst_name="rst_n",
                   ports=[dict(name=n, direction="input", text=f"input [31:0] {n}") for n in names])
        gui = default_gui_cfg()
        gui.update(draft=True, stim=[dict(sig=n, typ="fixed", val="0") for n in names])
        source = project/"ut_gui_config.json"
        source.write_bytes(json.dumps(dict(dut=dut, gui=gui)).encode())
        sha = digest(source)
        print(count, sha, flush=True)
        results = [[], []]
        for n in range(pairs+1):
            for i in (n % 2, 1 - n % 2):
                process = subprocess.run([builds[i]/"desktop_test", "--bench", project],
                                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                output = process.stdout
                rows = re.findall(r"Qt (filter|edit) ([\d.]+) ([\d.]+)", output)
                if process.returncode or [row[0] for row in rows] != ["filter", "edit"] or sha != digest(source):
                    raise RuntimeError(output)
                if n:
                    values = [float(v) for row in rows for v in row[1:]]
                    results[i].append(values)
                    print(n, i, *values, flush=True)
        for i, sample in enumerate(results):
            print("median", count, i, *map(median, zip(*sample)), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, nargs=2)
    parser.add_argument("pairs", type=int, nargs="?", default=7)
    parser.add_argument("--rows", type=int, nargs="+", default=[100, 1000, 10000])
    args = parser.parse_args()
    if min(args.pairs, *args.rows) < 1:
        parser.error("Pair and row counts must be positive")
    builds = [path.resolve() for path in args.build]
    for build in builds:
        print(build, digest(build/"desktop_test"))
    for size in args.rows:
        run(builds, size, args.pairs)
