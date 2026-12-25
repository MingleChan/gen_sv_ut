"""Linux: python3 bench_reuse.py BEFORE_CLI R1_CLI examples/increment.sv"""
from pathlib import Path
import shutil
from statistics import median
import subprocess
import sys
import tempfile
from time import perf_counter_ns


def sample(exe, folder, mib, warmup=False):
    start = perf_counter_ns()
    msg = subprocess.check_output(["make", "-s", "comp", "MODE=normal", "UVS=./compiler",
                                   "SVUT="+str(exe)], cwd=folder, timeout=30)
    ms = (perf_counter_ns() - start) / 1e6
    assert (b"reusing uvsim" in msg) == (not warmup)
    assert (folder / "uvsim").stat().st_size == mib * 1024 * 1024
    assert (folder / "calls").read_text() == "1\n"
    return ms


def compare(old, new, rtl):
    with tempfile.TemporaryDirectory() as tmp:
        for mib in (1, 16):
            dirs = []
            exes = (old, new)
            for i in range(2):
                root = Path(tmp) / f"ut-{mib}-{i}"
                subprocess.run([new, "-f", rtl, "-o", root], check=True, stdout=subprocess.DEVNULL)
                folder = root / "sim"
                compiler = folder / "compiler"
                compiler.write_text(f"#!/bin/sh\nset -e\necho 1 >> calls\ndd if=/dev/zero of=uvsim bs=1M count={mib} status=none\nchmod +x uvsim\n")
                compiler.chmod(0o755)
                dirs.append(folder)
            shutil.copy2(dirs[0] / "compiler", dirs[1] / "compiler")
            for i in range(2):
                sample(exes[i], dirs[i], mib, warmup=True)
                sample(exes[i], dirs[i], mib)
            times = [[], []]
            for n in range(15):
                for i in (n % 2, 1 - n % 2):
                    ms = sample(exes[i], dirs[i], mib)
                    print(mib, n + 1, i, f"{ms:.3f}")
                    times[i].append(ms)
            print(f"median ms ({mib} MiB)", *(f"{median(series):.3f}" for series in times))


if __name__ == "__main__":
    compare(*(Path(value).resolve() for value in sys.argv[1:]))
