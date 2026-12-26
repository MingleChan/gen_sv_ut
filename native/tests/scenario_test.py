"""Run with python3 scenario_test.py /path/to/svut [S01 S02 S03 | S04]."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
EXAMPLES = ROOT / "examples" / "scenarios"
DUT = ROOT / "examples" / "demo_alu.sv"
SVUT = None


def packed(width, reset=0, valid=1, opcode=0, a=0, b=0):
    flags = reset * 4 + valid * 2 + opcode
    return (flags << (2 * width)) | (a << width) | b


def memh(width, values):
    digits = (2 * width + 6) // 4
    return "".join(f"{value:0{digits}x}\n" for value in values).encode()


class Scenario(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        self.source = self.dir / "input.stim"
        self.output = self.dir / "output.memh"

    def invoke(self, *args, status=0):
        run = subprocess.run(args, cwd=self.dir, capture_output=True, text=True, timeout=20)
        self.assertEqual(run.returncode, status, f"{args}\n{run.stdout}\n{run.stderr}")
        return run.stdout + run.stderr

    def compile(self, source, *options, status=0):
        self.source.write_bytes(source.encode())
        self.output.unlink(missing_ok=True)
        log = self.invoke(SVUT, "scenario", self.source, "-o", self.output, *options, status=status)
        if status:
            self.assertFalse(self.output.exists())
            self.assertIn("[ERROR] scenario", log)
            return log
        data = self.output.read_bytes()
        self.assertIn(f"cycles={len(data.splitlines())} ", log)
        return data


class S01(Scenario):
    def test_all_widths(self):
        for w in range(1, 257):
            with self.subTest(width=w):
                mask = (1 << w) - 1
                sign = 1 << (w - 1)
                even = sum(1 << i for i in range(0, w, 2))
                source = ("a=zero b=ones\na=signed_min b=signed_max\na=alt5 b=alta\n"
                          f"repeat={w+1} a=walk1 b=walk0\n")
                pairs = [(0, mask), (sign, sign - 1), (even, mask ^ even)]
                pairs.extend((1 << (i % w), mask ^ (1 << (i % w))) for i in range(w + 1))
                wanted = memh(w, [packed(w, a=a, b=b) for a, b in pairs])
                self.assertEqual(self.compile(source, "--width", str(w)), wanted)

    def test_invalid_patterns_widths(self):
        for width in ("0", "257", "-1", "1.5", "4294967297"):
            self.compile("a=zero", "--width", width, status=2)
        for invalid in ("walk2", "signed", "altz"):
            self.assertIn("unknown pattern", self.compile(f"b={invalid}", status=2))


class S02(Scenario):
    def test_timing(self):
        source = ("# comment\r\nreset=1 repeat=2\r\n\n"
                  "a=0b11\tb=0X5 valid=1 opcode=1 repeat=2 idle=2 # trailing\n"
                  "valid=0 b=1\nidle=2\nreset=1 valid=1\na=7")
        wanted = [256, 256, 221, 0, 0, 221, 0, 0, 1, 0, 0, 384, 184]
        self.assertEqual(self.compile(source, "--width", "3"), memh(3, wanted))

    def test_random(self):
        seed = str(2**64 - 1)
        args = ("--seed", seed, "--width", "256")
        source = "repeat=8 opcode=rand a=rand b=rand"
        data = self.compile(source, *args)
        self.assertEqual(data, self.compile("b=rand repeat=8 a=rand opcode=rand", *args))
        self.assertNotEqual(data, self.compile(source, "--seed", "0", "--width", "256"))
        words = [int(row, 16) for row in data.splitlines()]
        self.assertEqual(len(set(words)), 8)
        # Reassemble from 64-bit draws. Each beat consumes 1 + 4 + 4, low limb first.
        limbs = self.compile("repeat=72 b=rand", "--width", "64", "--seed", seed)
        draws = [int(row, 16) & ((1 << 64)-1) for row in limbs.splitlines()]
        for i, word in enumerate(words):
            group = draws[9*i:9*i+9]
            a = sum(group[j+1] << (64*j) for j in range(4))
            b = sum(group[j+5] << (64*j) for j in range(4))
            self.assertEqual(word, packed(256, opcode=group[0] & 1, a=a, b=b))
        with_idle = self.compile(source + " idle=1", *args)
        self.assertEqual(with_idle, memh(256, [x for v in words for x in (v, 0)]))

    def test_bad_fields(self):
        cases = ("unknown=0", "a=1 a=0", "a=", "=2", "b", "reset=2", "valid=-1",
                 "valid=rand", "opcode=2", "opcode=1x", "repeat=0 a=0", "repeat=2",
                 "repeat=2 idle=1", "idle=0", "idle=-1", "a=0x", "b=0b2", "a=1_0",
                 "b=-2", "a=0xz", "a=1.5", "a=1=2", "a=" + "0"*257)
        for line in cases:
            with self.subTest(line=line):
                self.assertIn("line 3:", self.compile("a=1\n# ok\n" + line, status=2))
        for source in ("", " \t\n# nothing", "a=0\0", "a=0 #" + "x"*(1 << 20),
                       "a=0" + " "*4094 + "b=0"):
            self.compile(source, status=2)

    def test_input_budget(self):
        statement = "a=0" + " "*4090 + "b=1"
        self.assertEqual(len(statement), 4096)
        source = statement + "#" + "x" * ((1 << 20) - 4097)
        self.assertEqual(self.compile(source), b"200000001\n")
        self.assertIn("1 MiB", self.compile(source + "x", status=2))
        self.assertIn("4096", self.compile(statement.replace("b=", " b="), status=2))

    def test_cycle_budget(self):
        self.assertEqual(self.compile("idle=65536", "--width", "256"), (b"0"*129+b"\n")*65536)
        for case in ("idle=65537", "a=0 repeat=65537", "a=0 repeat=65536 idle=65536",
                     "idle=65535\na=1 idle=1", "repeat=18446744073709551616 a=0",
                     "idle=18446744073709551615"):
            self.compile(case, status=2)

    def test_arguments(self):
        self.assertIn("Usage:", self.invoke(SVUT, "scenario", "--help"))
        self.source.write_text("a=1", encoding="ascii")
        for args in ((), (self.source,), ("-o", self.output), (self.source, "-o"),
                     (self.source, "-o", self.output, "-o", self.source)):
            self.invoke(SVUT, "scenario", *args, status=2)
        for opts in (("--width",), ("--seed", "1", "--seed", "2"), ("--seed", "-1"),
                     ("--seed", str(2**64)), ("--width", "1", "--width", "2"),
                     ("--other", "3"), ("another.stim",)):
            self.compile("a=1", *opts, status=2)


class S03(Scenario):
    def test_literal_boundaries(self):
        for w in (1, 3, 4, 7, 8, 9, 31, 32, 63, 64, 65, 127, 128, 129, 255, 256):
            limit = 1 << w
            maximum = limit - 1
            data = self.compile(f"a={maximum} b={maximum:#x}\na={maximum:#b} opcode=1 reset=1 valid=1",
                                "--width", str(w))
            self.assertEqual(data, memh(w, [packed(w, a=maximum, b=maximum),
                                            packed(w, 1, 1, 1, maximum, 0)]))
            for over in (str(limit), hex(limit), bin(limit)):
                self.compile("valid=0 b=" + over, "--width", str(w), status=2)

    def test_example(self):
        source = (EXAMPLES / "demo_alu.stim").read_text(encoding="utf-8")
        golden = (EXAMPLES / "demo_alu.memh").read_bytes().replace(b"\r\n", b"\n")
        self.assertEqual(self.compile(source), golden)
        self.assertEqual(self.compile(source, "--width", "16", "--seed", "1"), golden)
        self.assertEqual(len(golden.splitlines()), 25)

    def test_file_failures(self):
        self.invoke(SVUT, "scenario", self.source, "-o", self.output, status=1)
        self.assertFalse(self.output.exists())
        self.source.write_bytes(b"a=1")
        self.output.write_bytes(b"preserve")
        for dest in (self.source, self.output, self.dir, self.dir / "absent" / "out"):
            self.invoke(SVUT, "scenario", self.source, "-o", dest, status=1)
        self.assertEqual(self.output.read_bytes(), b"preserve")
        self.assertEqual(self.source.read_bytes(), b"a=1")


class S04(Scenario):
    def build(self, width, dut=DUT):
        self.exe = self.dir / "sim.vvp"
        self.invoke("iverilog", "-g2012", "-Wall", "-s", "scenario_tb",
                    f"-Pscenario_tb.W={width}", "-o", self.exe, dut, EXAMPLES / "scenario_tb.sv")

    def replay(self, count, status=0):
        return self.invoke("vvp", self.exe, f"+MEM={self.output}", f"+N={count}", status=status)

    def test_real_alu(self):
        source = (EXAMPLES / "demo_alu.stim").read_text(encoding="utf-8")
        for w in (1, 3, 16, 65, 256):
            with self.subTest(width=w):
                self.compile(source, "--width", str(w))
                self.build(w)
                log = self.replay(25)
                self.assertIn(f"PASS W={w} cycles=25 reset=3 valid=14 bubble=8 flushed=1 checked=13", log)
                print(log.splitlines()[0], flush=True)

    def test_empty_pipeline_and_drain(self):
        self.build(16)
        for line, summary in (("reset=1", "reset=1 valid=0 bubble=0 flushed=0 checked=0"),
                              ("valid=0 a=ones", "reset=0 valid=0 bubble=1 flushed=0 checked=0"),
                              ("a=ones b=1", "reset=0 valid=1 bubble=0 flushed=0 checked=1")):
            self.compile(line)
            self.assertIn(summary, self.replay(1))

    def test_bad_memh(self):
        self.build(16)
        self.assertIn("missing +MEM", self.invoke("vvp", self.exe, status=1))
        self.assertIn("cannot open", self.replay(1, 1))
        for raw, error in ((b"", "empty vector"), (b"00000000x\n", "invalid hex"),
                           (b"00000\n", "invalid hex"), (b"0000000000\n", "expected newline"),
                           (b"800000000\n", "nonzero padding"), (b"000000000\n"*2, "cycle count")):
            self.output.write_bytes(raw)
            self.assertIn(error, self.replay(1, 1))

    def test_fault_detection(self):
        # Mutants exist only in the test's temporary directory.
        self.compile((EXAMPLES / "demo_alu.stim").read_text(encoding="utf-8"))
        original = DUT.read_text(encoding="utf-8")
        mutant = self.dir / "mutant.sv"
        for old, new, expected in (
            ("valid_o <= 0;", "valid_o <= 1;", "reset mismatch"),
            ("valid_o <= valid_q;", "valid_o <= valid_i;", "valid mismatch"),
            ("valid_q <= valid_i;", "valid_q <= valid_i | valid_q;", "valid mismatch"),
            ("{carry_o, result_o} <= value_q;", "{carry_o, result_o} <= {1'b0, value_q[W-1:0]};",
             "data mismatch"),
            ("data_a_i ^ data_b_i", "data_a_i | data_b_i", "data mismatch"),
        ):
            with self.subTest(fault=new):
                self.assertEqual(original.count(old), 1)
                mutant.write_text(original.replace(old, new), encoding="utf-8")
                self.build(16, mutant)
                log = self.replay(25, status=1)
                self.assertIn(expected, log)
                self.assertNotIn("PASS", log)
                print("Detected", expected, log.split("mismatch", 1)[1].splitlines()[0].strip(), flush=True)


if __name__ == "__main__":
    SVUT = Path(sys.argv.pop(1)).resolve()
    unittest.main(verbosity=2)
