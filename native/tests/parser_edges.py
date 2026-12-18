"""Native regressions where the reference loses text or accepts broken modules."""
from pathlib import Path
import subprocess
import sys
import tempfile

probe = Path(sys.argv[1]).resolve()


def check(path, *args, code=0):
    result = subprocess.run([probe, path, *args], capture_output=True, encoding="utf8", timeout=10)
    if result.returncode != code:
        raise AssertionError((result.returncode, result.stderr))
    return result.stdout if code == 0 else result.stderr


with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "bundle.sv"
    for bad in [path, Path(tmp)]:
        assert "Cannot read RTL file" in check(bad, code=1)

    # The old attribute regex spans the two wildcard event controls.
    source = """module a(input x, output reg y);
always @(*) y=x;
endmodule
module b(input u, output reg v);
always @(*) v=u;
endmodule"""
    path.write_text(source)
    assert check(path, "-E") == source
    assert check(path, "-m", "b").split("\0")[0] == "b"

    source = 'module m #(parameter string S="(*literal*)")(input a); endmodule'
    path.write_text('(* note="*)" *)' + source)
    assert check(path, "-E") == ' ' + source
    assert '"(*literal*)"' in check(path).split("\0")

    path.write_text("module a(input x); module b; endmodule")
    assert "Matching 'endmodule'" in check(path, "-m", "a", code=1)
