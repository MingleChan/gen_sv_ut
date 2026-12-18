"""Differential checks against e9dca22's unmodified core/parser.py."""
import contextlib
import difflib
import io
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PROBE = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(ROOT))
from core.parser import SvPreprocessor, SvRtlParser


def fields(d):
    yield from (d.module_name, str(d.dut_file), d.clk_name, int(d.has_clk_port),
                d.rst_name, int(d.has_rst_port), d.rst_pol)
    for directory in d.include_dirs:
        yield from ("include", directory)
    for define in d.defines:
        yield from ("define", define)
    for package in d.pkg_imports:
        yield from ("import", package)
    for p in d.params:
        yield from ("param", p.name, p.param_kind, p.data_type, p.default_val)
    for p in d.ports:
        yield from ("port", p.name, p.direction, p.data_type, int(p.is_signed),
                    p.packed_dim, p.unpacked_dim)
    for name, (typ, members) in d.interfaces.items():
        yield from ("interface", name, typ)
        for flat, member in members.items():
            yield from ("member", flat, member)


def reference(path, options, preprocess):
    errors = io.StringIO()
    with contextlib.redirect_stderr(errors):
        try:
            if preprocess:
                text = SvPreprocessor.preprocess(path, options.get("include_dirs"), options.get("defines"))
            else:
                d = SvRtlParser.parse_file(path, **options)
                text = "".join(f"{f}\0" for f in fields(d))
            return 0, text, errors.getvalue()
        except (ValueError, RuntimeError) as exc:
            return 1, "", errors.getvalue() + str(exc) + "\n"


def cases(tmp):
    for p in sorted((ROOT / "examples").glob("*.sv")):
        yield p.stem, p, {}, False

    inc = tmp / "头文件 dir"
    inc.mkdir()
    (inc / "types.svh").write_text('`include "width.svh"\n`define TIMES(a,b) ((a)*(b))\n')
    (inc / "width.svh").write_text('`define W 16\n')
    (tmp / "width.svh").write_text('`define W 3\n')
    (tmp / "cycle.svh").write_text('`include "cycle.svh"\n')
    (tmp / "guard.svh").write_text('`ifndef G\n`define G\n`include "guard.svh"\n`endif\n')

    def case(name, text, *, filename="bundle.sv", error=False, **opts):
        path = tmp / filename
        path.write_bytes(text if isinstance(text, bytes) else text.encode())
        return name, path, opts, error

    yield case("nested include", """`define HEAD "types.svh"
`include `HEAD
module m(input wire logic signed [`TIMES(`W,2)-1:0] a[0:1][0:2], b [0:2], inout tri io); endmodule""",
               include_dirs=[tmp / "empty", inc])
    yield case("file directory first", '`include "width.svh"\nmodule m(input [`W:0] a); endmodule',
               include_dirs=[inc])
    yield case("guard", '`include "guard.svh"\nmodule m; endmodule')
    yield case("missing include", '`include "absent.svh"\nmodule m(input a); endmodule')
    yield case("encoding", b'\xef\xbb\xbf/*\xe4\xb8\xad*/\r\nmodule m(\xffinput a);\rendmodule\r\n')
    yield case("continuation", '`define SIZE(a,b) ((a)+\\\r\n (b))\r\nmodule m(input [`SIZE(3,4):0] a); endmodule')
    yield case("macro nesting", """`define JOIN(a,b) a``b
`define F(x,y) (x+y)
`define G(x) `F(x,2)
`define Z() 0
`define OLD 2
`undef OLD
module `JOIN(to,p) #(parameter W=`G(foo(1,2)), V=`Z(), LAST=`OLD)
(input [W:0] `JOIN(data,_i)); endmodule""")
    yield case("recursive macros", "`define A `B\n`define B `A\nmodule m(input [`A:0] a); endmodule")
    yield case("quoted tokens", r'''`define X 42
`timescale 1ns/1ps
`default_nettype none
(* keep = "true" *) module m #(parameter string S="a,`X//b\"/*c*/", T=")") (
    input /* bus
    comment */ logic [`X:0] q); initial $display("module fake(input clk); endmodule"); endmodule''')
    conditional = """`ifdef A
`ifndef B
module a(input clk, rst_n); endmodule
`else
module ab; endmodule
`endif
`elsif B
module b(input [`W:0] b); endmodule
`else
module fallback; endmodule
`endif"""
    for flags in ([], ["A"], ["B", "W=8", "W=16"], ["A", "B"]):
        yield case(f"conditional {flags}", conditional, defines=flags)

    bundle = """module leaf #(parameter W=1)(input q); endmodule
module automatic chip(input logic clk); leaf #(.W((1+2))) u[0:1](clk); endmodule"""
    yield case("root", bundle)
    yield case("stem", bundle, filename="leaf.sv")
    yield case("explicit top", bundle, top_module="leaf")
    yield case("macromodule", "macromodule static m(input clk, rst); endmodule")
    yield case("header imports", """import top::*;
package p; import hidden::*; endpackage
module leaf; import skip::*; endmodule
module m import p::*; import top::*; #(parameter int W=2, D=W+1, parameter X=3,
localparam int Y=5) (input p::word_t q, output signed [D:0] y);
import ext::A; import ext::A; endmodule""", top_module="m")
    yield case("ANSI", """module m(input logic clk, rst_n, input wire logic signed [W-1:0] a,b,
       output var bit [ 3:0 ] [7:0] c [idx[2]:0][0:3], d, inout tri [7:0] io,
       input int unsigned size=foo(2,3), input reg flag=1'b0); endmodule""")
    yield case("legacy", """module m(y, a, b, clk, reset);
       parameter W=8; localparam N=W+1, P=N+1, UNUSED=P+1;
       input [P-1:0] a, b; output y; input clk,reset; reg signed [W:0] y;
       function foo; input [99:0] b; localparam H=42; endfunction
       task t; input [1:0] a; endtask
       specify specparam DELAY=1; endspecify
       endmodule""")
    yield case("legacy multiple refinements", """module m(a,b,c);
       input a; output b,c; reg signed [7:0] b[0:2], c[0:1]; endmodule""")
    yield case("local closure", """module m #(parameter W=2)(input [D-1:0] a, output [W-1:0] q);
       parameter H=W+1; localparam X=0; localparam D=H+K; localparam K=H*2;
       localparam W=4; endmodule""")
    yield case("local cycle", "module m(input [A:0] a); localparam A=B; localparam B=A; endmodule")
    iface = """interface bus(); logic clk, rst_n; bit [7:0] d[0:1]; wire ack;
        modport m(input clk, rst_n, d, output ack); endinterface
        module top(bus.m a, bus.m b, input real_clock, sys_reset_b); endmodule"""
    yield case("two interfaces", iface)
    yield case("excluded interface override", iface, clk_override="a__clk", rst_override="a__rst_n")
    for names in ["clk_i,CLK,Reset_N,reset", "i_clk, aclk, arst", "core_clock_en, core_rst_l",
                  "PCLK,PRESETN", "hclk, reset", "[3:0] clk, input tb_clk, tb_rst_n"]:
        yield case("pin " + names, f"module m(input {names}); endmodule")
    yield case("overrides", "module m(input [2:0] custom, n); endmodule",
               clk_override="custom", rst_override="n", rst_pol_override="HIGH")
    yield case("missing overrides", "module m(input clk, rst); endmodule",
               clk_override="slow_clk", rst_override="arst_n")
    for label, text in [
        ("no module", "// module comment; endmodule"),
        ("duplicate module", "module a; endmodule module a; endmodule"),
        ("ambiguous", "module a; endmodule module b; endmodule"),
        ("missing end", "module m(input a);"),
        ("duplicate port", "module m(input a, output a); endmodule"),
        ("missing port", "module m(x,y); input x; endmodule"),
        ("bad port", "module m(input [1:0]); endmodule"),
        ("unbalanced", "module m(input a; endmodule"),
        ("bad argument count", "`define A(x,y) x+y\nmodule m(input [`A(0):0] a); endmodule"),
        ("unterminated comment", "module m;\n/* unfinished"),
        ("include loop", '`include "cycle.svh"'),
        ("unexpected endif", "`endif"),
        ("unexpected else", "`else"),
        ("unexpected elsif", "`elsif A"),
        ("missing endif", "`ifndef TEST\nmodule m; endmodule"),
        ("missing interface", "module m(link.sink bus); endmodule"),
        ("missing modport", iface.replace("bus.m a", "bus.bad a")),
        ("unsupported member", iface.replace("output ack", "output missing")),
    ]:
        yield case(label, text, error=True)
    yield case("unknown top", bundle, top_module="unknown", error=True)
    yield case("bad define", bundle, defines=["-1=invalid"], error=True)
    yield case("pin collision", bundle, clk_override="clk", rst_override="clk", error=True)
    ports = ",".join(f"input logic [31:0] p{i}" for i in range(10000))
    yield case("10k ports", f"module m(input clk, rst_n, {ports}); endmodule")


def main():
    count = rejected = 0
    failures = []
    with tempfile.TemporaryDirectory(prefix="svut 空格 ") as directory:
        for label, path, opts, error in cases(Path(directory)):
            args = [PROBE, path]
            for key, flag in [("top_module", "-m"), ("clk_override", "--clk"),
                              ("rst_override", "--rst"), ("rst_pol_override", "--rst_pol")]:
                if key in opts:
                    args.extend([flag, opts[key]])
            for key, flag in [("include_dirs", "-I"), ("defines", "-D")]:
                for value in opts.get(key, []):
                    args.extend([flag, value])
            for preprocess in (True, False):
                expected = reference(path, opts, preprocess)
                if not preprocess and expected[0] != int(error):
                    raise AssertionError(f"{label}: invalid reference fixture {expected[2]}")
                result = subprocess.run(args + (["-E"] if preprocess else []), timeout=20,
                                        capture_output=True, encoding="utf8")
                actual = (result.returncode, result.stdout, result.stderr)
                if expected != actual:
                    failures.append(label)
                    print(f"{label}, preprocess={preprocess}, rc={expected[0]} vs {actual[0]}")
                    for a, b in zip(expected[1:], actual[1:]):
                        if a == b:
                            continue
                        print("".join(difflib.unified_diff(a.replace("\0", "\n").splitlines(True),
                              b.replace("\0", "\n").splitlines(True), "python", "native"))[:1000])
            count += 1
            rejected += int(error)
    print(f"{count} cases, {rejected} expected errors, {2*count} comparisons, {len(failures)} mismatches")
    if failures:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
