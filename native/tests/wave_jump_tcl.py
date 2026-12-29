"""Exercise the generated GTKWave Tcl in real Tcl with controlled mock API.
Not a real GTKWave or vendor viewer test; the mock explicitly asserts arguments.
"""
import pathlib
import subprocess
import sys
import tempfile

exe, tclsh = sys.argv[1:3]
with tempfile.TemporaryDirectory(prefix="svut-d05-") as temp:
    root = pathlib.Path(temp) / "中文 工程"
    subprocess.run([exe, str(root)], check=True)
    script = root / "jump 中文.tcl"
    receipt = root / "receipt 中文.txt"
    def run(kind, expected):
        receipt.unlink(missing_ok=True)
        harness = root / "controlled tcl.tcl"
        # Source is an exact Tcl data string via hex, not inline untrusted path.
        script_hex = str(script).encode().hex()
        harness.write_text(
            r'''namespace eval gtkwave {variable marker -1}
proc gtkwave::getTimeDimension {} {return DIM}
proc gtkwave::getTimeZero {} {return ZERO}
proc gtkwave::getMinTime {} {return 0}
proc gtkwave::getMaxTime {} {return MAX}
proc gtkwave::addSignalsFromList {signals} {
  if {$signals ne [list {top.clk} {top.bus[3:0]}]} {error "wrong actual signal group"}
  return COUNT
}
proc gtkwave::setFromEntry {target} {if {$target != 405} {error "wrong actual start time"}}
proc gtkwave::setMarker {target} {variable marker; set marker $target}
proc gtkwave::getMarker {} {variable marker; return [expr {$marker + DELTA}]}
'''.replace("DIM", "m" if kind == "precision" else "n")
            .replace("ZERO", "1" if kind == "origin" else "0")
            .replace("MAX", "404" if kind == "range" else "1000")
            .replace("COUNT", "1" if kind == "group" else "2")
            .replace("DELTA", "1" if kind == "marker" else "0")
            + ("rename gtkwave::getMarker {}\n" if kind == "capability" else "")
            + f"source [encoding convertfrom utf-8 [binary format H* {script_hex}]]\n",
            encoding="utf-8",
        )
        subprocess.run([tclsh, str(harness)], check=True, timeout=10)
        actual = receipt.read_text(encoding="utf-8").strip()
        assert actual.startswith(expected), (kind, actual, expected)
        print(kind, actual)
    run("exact", "EXACT 405000000 405 n 2")
    run("precision", "MANUAL time not exactly representable")
    run("origin", "MANUAL unknown GTKWave time dimension/origin")
    run("range", "MANUAL time outside actual wave range")
    run("group", "MANUAL some exact hierarchical signals unavailable")
    run("marker", "MANUAL marker readback differs")
    run("capability", "MANUAL missing qualified GTKWave Tcl capability")
