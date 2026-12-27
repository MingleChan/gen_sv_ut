"""python3 native/tests/vectors_test.py SVUT [--scenario-cli BASELINE] [S06 S09]"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import tempfile
import unittest

EXAMPLES = Path(__file__).resolve().parents[2] / "examples" / "vectors"
MAP = "clock=tick,a=lhs,b=rhs,opcode=op,valid=en,reset=rst"
HEADER = "clock,reset,valid,opcode,a,b\n"
SVUT = SCENARIO = None


def packed(w, a, b, opcode=0, valid=1, reset=0):
    flags = 4 * reset + 2 * valid + opcode
    mask = (1 << w) - 1
    word = (flags << (2 * w)) | ((a & mask) << w) | (b & mask)
    return f"{word:0{(2*w+6)//4}x}\n"


class Vectors(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        self.input = self.dir / "sample.csv"
        self.out = self.dir / "output.memh"

    def vectors(self, *args, rc=0):
        p = subprocess.run([SVUT, "vectors", *args], cwd=self.dir, text=True,
                           capture_output=True, timeout=20)
        self.assertEqual(p.returncode, rc, f"{args}\n{p.stdout[:1000]}\n{p.stderr}")
        if rc:
            self.assertIn("[ERROR] vectors:", p.stderr)
            self.assertEqual(p.stdout, "")
            return p.stderr
        self.assertEqual(p.stderr, "")
        return p.stdout

    def write(self, text):
        self.input.write_bytes(text.encode())

    def generate(self, *args):
        self.out.unlink(missing_ok=True)
        log = self.vectors(*args, "-o", self.out)
        data = self.out.read_bytes().decode("ascii")
        self.assertIn(f"cycles={len(data.splitlines())} ", log)
        return data, log


class S06(Vectors):
    def test_examples(self):
        baseline = self.dir / "baseline.memh"
        subprocess.run([SCENARIO, "scenario", EXAMPLES/"alu.stim", "--width", "8",
                        "-o", baseline], check=True, capture_output=True, timeout=20)
        args = ["--width", "8", "--signed", "a,b"]
        csv, _ = self.generate("import", EXAMPLES/"alu.csv", "--map", MAP, *args)
        txt, _ = self.generate("import", EXAMPLES/"alu.txt", *args)
        self.assertEqual(csv, txt)
        self.assertEqual(csv.encode(), baseline.read_bytes())
        self.assertEqual(csv, "40000\n2ff01\n3807f\n00000\n27fff\n0fe80\n")

    def test_preview_and_clock(self):
        self.write('\ufeff"tick",b,a,opcode,valid,reset,info\r\n'
                   '1,0X1f, "-1" ,0x0,1,0,"note, ""ok"""\r\n3,1,-0x10,1,0,1,last')
        args = ["import", self.input, "--width", "5", "--signed", "a", "--map", "clock=tick"]
        preview = self.vectors(*args, "--preview")
        self.assertEqual(list(self.dir.iterdir()), [self.input])
        self.assertEqual(preview.splitlines(), [
            "line=2 clock=1 idle=1 reset=0 valid=1 opcode=0 a=0x1f b=0x1f memh=0bff",
            "line=3 clock=3 idle=1 reset=1 valid=0 opcode=1 a=0x10 b=0x01 memh=1601",
            "cycles=4 width=5"])
        data, _ = self.generate(*args)
        self.assertEqual(data, "0000\n0bff\n0000\n1601\n")

    def test_signed_all_widths(self):
        for w in range(1, 257):
            with self.subTest(width=w):
                sign = 1 << (w-1)
                self.write(HEADER + f"0,0,1,0,{-sign},{sign-1}\n"
                           f"1,0,1,1,{hex(2*sign-1)},-{hex(sign)}\n"
                           f"2,0,0,0,-0,{-(sign//3)}\n")
                data, _ = self.generate("import", self.input, "--width", str(w), "--signed", "b,a")
                self.assertEqual(data, packed(w, -sign, sign-1) + packed(w, -1, -sign, 1)
                                 + packed(w, 0, -(sign//3), valid=0))

    def test_ranges(self):
        for width in [1, 5, 8, 64, 65, 127, 256]:
            sign = 1 << (width-1)
            for signed, value in [(True, sign), (True, -sign-1), (True, hex(2*sign)),
                                  (True, "-"+hex(sign+1)), (False, -1), (False, 2*sign)]:
                with self.subTest(width=width, value=value):
                    self.write(HEADER+f"0,0,0,1,0,{value}\n")
                    opts = ["--signed", "b"] if signed else []
                    err = self.vectors("import", self.input, "--width", str(width), *opts,
                                       "-o", self.out, rc=2)
                    self.assertIn("line 2, column 6: b (b)", err)
                    self.assertFalse(self.out.exists())

    def test_bad_records(self):
        start = HEADER + "0,0,1,1,0,0\n"
        for data, where, msg in [
            (start+"1,0,1,0,2", (3, 6), "missing column"),
            (start+"1,0,1,1,,0", (3, 5), "empty value"),
            (start+"1,0,1,1,2,3,4", (3, 7), "extra column"),
            (start+"0,0,1,1,1,2", (3, 1), "increase"),
            (start+"65536,0,1,1,0,0", (3, 1), "clock"),
            (start+"1,2,1,0,0,0", (3, 2), "reset"),
            (start+"1,0,x,1,1,1", (3, 3), "valid"),
            (start+"1,0,1,0x2,1,1", (3, 4), "opcode"),
            (start+"1,0,1,0,rand,5", (3, 5), "invalid digit"),
            (start+"1,0,1,0,0,0x", (3, 6), "digits"),
            (start+'1,0,1,0,"2,3', (3, 5), "quote"),
            ("clock,reset,valid,opcode,a,a", (1, 6), "duplicate"),
            ("clock,reset,valid,opcode,a", (1, 6), "missing column b"),
            ("clock,reset,,opcode,a,b", (1, 3), "empty header"),
        ]:
            with self.subTest(source=data):
                self.write(data)
                for mode in [["--preview"], ["-o", self.out]]:
                    err = self.vectors("import", self.input, *mode, rc=2)
                    self.assertIn("line %s, column %s" % where, err)
                    self.assertIn(msg, err)
                self.assertFalse(self.out.exists())

    def test_txt_mapping(self):
        self.write("# description\ntick\trst\ten\top\tlhs\trhs\n\n0 0 1 0 15 0xF\n")
        opts = ["import", self.input, "--format", "txt", "--map", MAP, "--width", "4"]
        log = self.vectors(*opts, "--preview")
        self.assertIn("line=4 clock=0", log)
        self.assertIn("memh=2ff", log)
        self.write("# c\ntick rst en op lhs rhs\n0 0 1 0 15")
        self.assertIn("line 3, column 6", self.vectors(*opts, "--preview", rc=2))
        self.write(HEADER+"0,0,1,0,3,1")
        self.assertIn("line 1, column 5", self.vectors("import", self.input, "--map", "b=a",
                                                       "--preview", rc=2))

    def test_limits_and_output(self):
        self.write(HEADER + "65535,0,1,0,0,1")
        data, _ = self.generate("import", self.input, "--width", "1")
        self.assertEqual(data, "00\n"*65535+"09\n")
        original = self.input.read_bytes()
        for path in [self.input, self.out, self.dir/"missing"/"x"]:
            self.vectors("import", self.input, "-o", path, rc=1)
        self.assertEqual(original, self.input.read_bytes())
        self.assertEqual(data.encode(), self.out.read_bytes())
        self.assertFalse(list(self.dir.glob("*.tmp-*")))
        for text in ["", HEADER, "a"*4097, "x,"*128+"x", "x"*(1024*1024+1),
                     HEADER+"0,0,1,1,1,1\0"]:
            self.write(text)
            self.vectors("import", self.input, "--preview", rc=2)

    def test_dense_limit(self):
        self.write(HEADER + "".join(f"{i},0,1,0,0,1\n" for i in range(65536)))
        data, _ = self.generate("import", self.input, "--width", "256")
        self.assertEqual(data, ("2" + "0" * 127 + "1\n") * 65536)

    def test_publish_race(self):
        self.write(HEADER + "0,0,1,0,0,1")
        def run(width):
            return subprocess.run([SVUT, "vectors", "import", self.input, "--width",
                                   str(width), "-o", self.out], capture_output=True, timeout=20)
        with ThreadPoolExecutor(max_workers=2) as pool:
            results = list(pool.map(run, (1, 256)))
        self.assertEqual(sorted(p.returncode for p in results), [0, 1])
        winner = 1 if results[0].returncode == 0 else 256
        self.assertEqual(self.out.read_bytes(), packed(winner, 0, 1).encode())
        self.assertFalse(list(self.dir.glob("*.tmp-*")))

    def test_options(self):
        self.assertIn("vectors import", self.vectors("--help"))
        self.write(HEADER+"0,0,1,0,0,0")
        for options in [[], ["--preview", "-o", self.out], ["--map", "a=x,a=y", "--preview"],
                        ["--signed", "clock", "--preview"], ["--format", "tsv", "--preview"],
                        ["--width", "0", "--preview"], ["--preview", "--preview"]]:
            self.vectors("import", self.input, *options, rc=2)
        self.assertFalse(self.out.exists())
        self.vectors("import", "missing.csv", "--preview", rc=1)


class S09(Vectors):
    def test_all_widths(self):
        for w in range(1, 257):
            with self.subTest(width=w):
                sign = 1 << (w-1)
                mask = 2*sign-1
                pairs = [("carry", mask, 1)]
                if w > 1:
                    pairs.append(("overflow_positive", sign-1, 1))
                pairs.append(("overflow_negative", -sign, -1))
                for name, amount in [("0", 0), ("W-1", w-1), ("W", w), ("W+1", w+1)]:
                    if amount <= mask:
                        pairs.append(("shift_"+name, sign | 1, amount))
                pairs.extend([("divide_by_zero", 1, 0), ("min_div_minus_one", -sign, -1)])
                data, log = self.generate("arithmetic", "--width", str(w))
                self.assertEqual(data, "".join(packed(w, a, b) for _, a, b in pairs))
                cases = [line.split()[0][5:] for line in log.splitlines() if line.startswith("case=")]
                self.assertEqual(cases, [name for name, _, _ in pairs])
                self.assertIn("division_expected=spec-defined", log)
                self.assertEqual(log.count("SKIP case="), 2 if w == 1 else 0)

    def test_shift_field(self):
        for w, bits in [(1, 1), (8, 3), (9, 3), (16, 4), (255, 8), (256, 8), (256, 9)]:
            with self.subTest(width=w, shift_width=bits):
                data, log = self.generate("arithmetic", "--op", "shift", "--opcode", "1",
                                          "--width", str(w), "--shift-width", str(bits))
                counts = [0, w-1, w, w+1]
                expected = [packed(w, 1 | (1 << (w-1)), n, 1) for n in counts if n < (1 << bits)]
                self.assertEqual(data, "".join(expected))
                for n in counts:
                    if n >= (1 << bits):
                        self.assertIn(f"count={n} shift_width={bits} reason=unrepresentable", log)
                self.assertNotIn("division_expected", log)

    def test_groups_and_preview(self):
        preview = self.vectors("arithmetic", "--op", "div", "--width", "8", "--preview")
        self.assertIn("case=divide_by_zero", preview)
        self.assertIn("case=min_div_minus_one", preview)
        self.assertIn("division_expected=spec-defined", preview)
        self.assertNotIn("case=carry", preview)
        self.assertFalse(list(self.dir.iterdir()))
        data, log = self.generate("arithmetic", "--op", "add", "--width", "8")
        self.assertEqual(data, "2ff01\n27f01\n280ff\n")
        self.assertEqual(data, (EXAMPLES / "add8.memh").read_text(encoding="ascii"))
        self.assertNotIn("case=shift", log)
        self.assertNotIn("case=divide", log)

    def test_reject(self):
        for key, value in [("--width", "257"), ("--width", "0"), ("--op", "mul"),
                           ("--opcode", "2"), ("--shift-width", "0"), ("--shift-width", "17"),
                           ("--signed", "a"), ("--width", "1.5")]:
            self.vectors("arithmetic", key, value, "-o", self.out, rc=2)
            self.assertFalse(self.out.exists())
        self.out.write_bytes(b"untouched")
        self.vectors("arithmetic", "-o", self.out, rc=1)
        self.assertEqual(self.out.read_bytes(), b"untouched")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("svut", type=Path)
    parser.add_argument("--scenario-cli", type=Path)
    args, tests = parser.parse_known_args()
    SVUT = args.svut.resolve()
    SCENARIO = (args.scenario_cli or SVUT).resolve()
    unittest.main(argv=[__file__, *tests], verbosity=2)
