"""F07 exact fixed point: independent Fraction oracle and physical Icarus package."""
from fractions import Fraction
from pathlib import Path
import copy
import json
import random
import subprocess
import sys
import tempfile

cli, iverilog, vvp = (str(Path(x).resolve()) for x in sys.argv[1:4])


def bits(value, w):
    return format(value & ((1 << w) - 1), f"0{w}b")


def decode(value, w):
    value = int(value, 2)
    return value - (1 << w) if value >> (w - 1) else value


def quant(value, cfg):
    x = value * (1 << cfg["fraction"])
    if cfg["round"] == "Floor":
        q = x.numerator // x.denominator
    elif cfg["round"] == "RTZ":
        q = int(x)
    else:
        q = round(x)  # Fraction's exact bankers rounding, independent of C++/SV
    w = cfg["width"]
    mn, mx = -(1 << (w - 1)), (1 << (w - 1)) - 1
    if not mn <= q <= mx:
        if cfg["overflow"] == "reject":
            raise OverflowError
        if cfg["overflow"] == "saturate":
            q = min(mx, max(mn, q))
        else:
            q = decode(bits(q, w), w)
    return Fraction(q, 1 << cfg["fraction"]), bits(q, w)


def reference(spec, inputs):
    values = {}
    try:
        for row in spec["operands"]:
            raw = inputs[row["id"]]
            if any(x not in "01" for x in raw):
                return "UNKNOWN", None
            values[row["id"]] = (Fraction(decode(raw, row["width"]), 1 << row["fraction"]), raw)
        for row in spec["stages"]:
            a, b = values[row["lhs"]][0], values[row["rhs"]][0]
            if row["op"] == "add":
                value = a + b
            elif row["op"] == "sub":
                value = a - b
            elif row["op"] == "mul":
                value = a * b
            else:
                if b == 0:
                    return "DIVIDE_ZERO", None
                value = a / b
            intermediate, _ = quant(value, row["intermediate"])
            values[row["id"]] = quant(intermediate, row["result"])
        return "OK", values[spec["output"]][1]
    except OverflowError:
        return "OVERFLOW", None


def fmt(w, f):
    return dict(width=w, fraction=f, encoding="twos-complement")


def q(w, f, rnd, ovf, at):
    return {**fmt(w, f), "round": rnd, "overflow": ovf, "truncate": at}


def spec(op="add", w=8, f=3, iw=32, inf=8, ow=8, of=2, rnd="RNE", ovf="saturate"):
    return dict(schema="svut.fixed-point.v1",
                operands=[dict(id="a", **fmt(w, f)), dict(id="b", **fmt(w, f))],
                stages=[dict(id="r", op=op, lhs="a", rhs="b", sign_extension="sign",
                             intermediate=q(iw, inf, rnd, "reject", "after_operation"),
                             result=q(ow, of, rnd, ovf, "after_intermediate"))],
                output="r", on_unknown="fail", on_divide_zero="fail",
                tolerance=dict(mode="ulp", ulp="1"))


def dump(path, value):
    path.write_text(json.dumps(value, separators=(",", ":")))


def command(*args, rc=None, decode_json=True):
    p = subprocess.run([cli, "fixed-point", *map(str, args)], text=True, capture_output=True, timeout=30)
    if rc is not None:
        assert p.returncode == rc, (args, p.returncode, p.stdout, p.stderr)
    if decode_json:
        try:
            return p, json.loads(p.stdout)
        except Exception:
            raise AssertionError((args, p.returncode, p.stdout, p.stderr))
    return p, p.stdout


def check_one(folder, contract, samples, check_sv=True):
    declaration, inputs = folder / "spec.json", folder / "inputs.json"
    dump(declaration, contract)
    code = {"OK": 0, "UNKNOWN": 1, "DIVIDE_ZERO": 2, "OVERFLOW": 3}
    result_w = next(s["result"]["width"] for s in contract["stages"] if s["id"] == contract["output"])
    sv_cases = []
    for vector in samples:
        dump(inputs, vector)
        status, expected = reference(contract, vector)
        _, out = command("evaluate", declaration, inputs, rc=int(status != "OK"))
        assert out["schema"] == "svut.fixed-point.result.v1", out
        assert out["status"] == status, (contract, vector, expected, out)
        if status == "OK":
            assert out["expected"] == expected and len(out["expected"]) == result_w, (vector, expected, out)
        else:
            assert out.get("expected") is None, out
        operands = ", ".join(f"{r['width']}'b{vector[r['id']]}" for r in contract["operands"])
        sv_cases.append(f"    actual=fp_eval({operands});")
        sv_cases.append(f"    if (actual[{result_w+2}:{result_w}] !== 3'd{code[status]}) $fatal(1,\"status {len(sv_cases)} %b\", actual);")
        if status == "OK":
            sv_cases.append(f"    if (actual[{result_w-1}:0] !== {result_w}'b{expected}) $fatal(1,\"result {len(sv_cases)} %b\", actual);")
        else:
            sv_cases.append(f"    if ((^actual[{result_w-1}:0]) !== 1'bx) $fatal(1,\"fault produced known bits\");")
    if not check_sv:
        return
    _, package = command("sv", declaration, rc=0, decode_json=False)
    (folder / "f07.sv").write_text(package)
    # The SV comparator uses the same explicit tolerance contract. These
    # three calls check a signed boundary and unknown values independently.
    # Derive exact comparison expectations independently for every tested
    # tolerance, including one-bit output and sign-crossing distance.
    tolerance=contract["tolerance"]
    fraction=next(s["result"]["fraction"] for s in contract["stages"] if s["id"]==contract["output"])
    ulp=Fraction(tolerance.get("ulp","0"))
    absolute=Fraction(tolerance.get("absolute","0"))*(1<<fraction)
    threshold={"ulp":ulp,"absolute":absolute,"both":min(ulp,absolute),"either":max(ulp,absolute)}[tolerance["mode"]]
    for a,b in [(0,0),(-1,0),(-1,(1 if result_w>1 else 0)),(-(1<<(result_w-1)),(1<<(result_w-1))-1)]:
        expected=int(abs(a-b)>threshold)
        sv_cases.append(f"    if (fp_compare({result_w}'b{bits(a,result_w)},{result_w}'b{bits(b,result_w)}) !== 2'd{expected}) $fatal(1,\"exact signed tolerance\");")
    sv_cases.append(f"    if (fp_compare({result_w}'b{'x'*result_w},{result_w}'b{'x'*result_w}) !== 2'd2) $fatal(1,\"same unknown\");")
    (folder / "test.sv").write_text("module test; import svut_fixed_point_pkg::*;\n"
                                   f"logic [{result_w+2}:0] actual; initial begin\n" +
                                   "\n".join(sv_cases) + '\n$display("F07 ACTUAL SV PASS"); $finish; end endmodule\n')
    subprocess.run([iverilog, "-g2012", "-s", "test", "-o", str(folder / "sim"),
                    str(folder / "f07.sv"), str(folder / "test.sv")], check=True, timeout=30)
    output = subprocess.run([vvp, str(folder / "sim")], check=True, capture_output=True, text=True, timeout=30)
    assert "F07 ACTUAL SV PASS" in output.stdout, output.stdout


with tempfile.TemporaryDirectory() as d:
    root = Path(d)
    rng = random.Random(7123)
    # Explicit positive/negative half LSB, nearest even, truncation toward zero,
    # floor and one-bit-outside output bounds. Mixed signedness is not guessed.
    samples = [{"a": bits(a, 8), "b": bits(b, 8)}
               for a, b in [(1,0),(3,0),(-1,0),(-3,0),(127,127),(-128,-128),(127,128),
                            (63,0),(64,0),(-64,0),(-65,0),(-128,127),(0,0),(1,-1)]]
    samples += [{"a": bits(rng.randrange(-128,128),8), "b": bits(rng.randrange(-128,128),8)} for _ in range(22)]
    samples += [{"a": "x0000001","b":bits(1,8)},{"a":bits(1,8),"b":"0000000z"}]
    for rounding in ["RNE","RTZ","Floor"]:
        for overflow in ["saturate","wrap","reject"]:
            check_one(root,spec(rnd=rounding,ovf=overflow,ow=6),samples)
    for op in ["sub","mul","div"]:
        check_one(root,spec(op=op,iw=25,inf=5,ow=9,of=4),samples)
    # Multi-stage operation intentionally rounds at both declared sites.
    chain=spec(op="mul")
    chain["stages"].append(dict(id="r2",op="add",lhs="r",rhs="b",sign_extension="sign",
        intermediate=q(20,4,"Floor","reject","after_operation"),
        result=q(9,3,"RTZ","wrap","after_intermediate")))
    chain["output"]="r2"
    check_one(root,chain,samples)
    # Real data well beyond 64 and 128 host bits.
    w=257
    huge=spec(op="mul",w=w,f=129,iw=1024,inf=258,ow=257,of=129)
    bigsamples=[{"a":bits(a,w),"b":bits(b,w)}
                for a,b in [((1<<256)-1,(1<<128)+1),(-(1<<256),1<<129),
                            (-(1<<255),-(1<<255)),(3,-7),(1<<127,4)]]
    check_one(root,huge,bigsamples)
    one=spec(w=8,f=0,iw=16,inf=0,ow=1,of=0); one["tolerance"]={"mode":"ulp","ulp":"0"}
    check_one(root,one,[{"a":bits(a,8),"b":bits(b,8)} for a,b in [(0,0),(-1,0),(1,0),(-2,0)]])

    decl, inp=root/"spec.json",root/"inputs.json"
    dump(inp,{"a":"00000001","b":"00000000"})
    for field in ["truncate","round","overflow","encoding","fraction","width"]:
        bad=spec();del bad["stages"][0]["intermediate"][field];dump(decl,bad)
        _, body=command("evaluate",decl,inp,rc=2);assert body["status"]=="INVALID",body
    bad=spec();bad["stages"][0]["sign_extension"]="zero";dump(decl,bad)
    assert command("evaluate",decl,inp,rc=2)[1]["status"]=="INVALID"
    bad=spec();del bad["stages"][0]["result"]["truncate"];dump(decl,bad)
    assert command("evaluate",decl,inp,rc=2)[1]["status"]=="INVALID"
    bad=spec();bad["on_divide_zero"]="zero";dump(decl,bad)
    assert command("evaluate",decl,inp,rc=2)[1]["status"]=="INVALID"
    bad=spec();bad["stages"][0]["result"]["fraction"]=9;dump(decl,bad)
    assert command("evaluate",decl,inp,rc=2)[1]["status"]=="INVALID"
    dump(decl,spec());dump(inp,{"a":"001","b":"00000000"})
    assert command("evaluate",decl,inp,rc=2)[1]["status"]=="INVALID"

    # ABS tolerance exactly 1/4 at F=2; integer bit difference is one ULP.
    for tolerance in [{"mode":"absolute","absolute":"0.25"},{"mode":"ulp","ulp":"1"},
                      {"mode":"both","absolute":"0.5","ulp":"1"},
                      {"mode":"either","absolute":"0.25","ulp":"0"}]:
        s=spec();s["tolerance"]=tolerance;dump(decl,s)
        check_one(root,s,[{"a":bits(-3,8),"b":bits(0,8)}])
        _, equal=command("compare",decl,bits(-1,8),bits(0,8),rc=0)
        assert equal["status"]=="MATCH" and equal["difference_ulp"]=="1",equal
        _, outside=command("compare",decl,bits(-1,8),bits(1,8),rc=1)
        assert outside["status"]=="DIFF" and outside["difference_ulp"]=="2",outside
        assert command("compare",decl,"xxxxxxxx","xxxxxxxx",rc=1)[1]["status"]=="UNKNOWN"
        assert command("compare",decl,"0000000z","00000000",rc=1)[1]["status"]=="UNKNOWN"
    wideTolerance=spec();wideTolerance["tolerance"]={"mode":"ulp","ulp":"9999999999999999999999999999999999999999"}
    check_one(root,wideTolerance,[{"a":bits(1,8),"b":bits(1,8)}])
    s=spec();s["tolerance"]={"mode":"absolute","absolute":0.25};dump(decl,s)
    assert command("compare",decl,bits(0,8),bits(0,8),rc=2)[1]["status"]=="INVALID"
print("F07 independent Fraction and generated real SV comparison contract PASS")
