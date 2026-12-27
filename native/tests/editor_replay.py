"""Exercise the editor's exported file directly against demo_alu."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main(editor, svut, iverilog, vvp):
    root = Path(__file__).resolve().parents[2]
    examples = root / "examples"
    with tempfile.TemporaryDirectory(prefix="svut-editor-") as tmp:
        export = Path(tmp) / "editor.memh"
        sim = Path(tmp) / "alu.vvp"
        subprocess.run([editor, svut, root], cwd=tmp, check=True, timeout=45,
                       env=dict(os.environ, SVUT_EDITOR_MEMH=str(export)))
        if export.read_bytes() != (examples / "scenarios/demo_alu.memh").read_bytes():
            raise ValueError("Editor export differs from the checked-in 25-cycle reference")
        subprocess.run([iverilog, "-g2012", "-s", "scenario_tb", "-Pscenario_tb.W=16",
                        "-o", sim, examples / "demo_alu.sv", examples / "scenarios/scenario_tb.sv"],
                       cwd=tmp, check=True, timeout=15)
        result = subprocess.run([vvp, sim, f"+MEM={export}", "+N=25"], cwd=tmp,
                                check=True, text=True, stdout=subprocess.PIPE, timeout=15)
        print(result.stdout, end="")
        if "PASS W=16 cycles=25 reset=3 valid=14 bubble=8 flushed=1 checked=13" not in result.stdout:
            raise ValueError("Unexpected ALU replay counters")


if __name__ == "__main__":
    main(*sys.argv[1:])
