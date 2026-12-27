"""Build the generated two-state scoreboard bench in isolation and check its evidence."""
from pathlib import Path
import subprocess
import sys
import tempfile

import field_class

tests = Path(__file__).resolve().parent
with tempfile.TemporaryDirectory(prefix="svut-class-") as folder:
    tmp = Path(folder)
    project = tmp / "project"
    subprocess.run([sys.argv[1], "-f", tests / "field_dut.sv", "-o", project],
                   check=True, timeout=30, stdout=subprocess.DEVNULL)
    build = tmp / "obj"
    subprocess.run([sys.argv[2], "--binary", "-CFLAGS", "-std=c++20", "-Wno-fatal",
                    "--Mdir", build, "-j", "1", "--top-module", "field_scoreboard",
                    "-I" + str(project / "tb/env"), tests / "field_scoreboard.sv"],
                   cwd=tmp, check=True, timeout=240)
    field_class.main(build / "Vfield_scoreboard")
