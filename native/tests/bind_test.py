"""Read-only I02/I03 CLI tests. Usage: python3 -B native/tests/bind_test.py /path/to/svut"""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SVUT = Path(sys.argv.pop(1)).resolve()
STATE = ".ut-state.json"

DUAL = """module dual #(parameter int W=17) (
    input logic clk_a, clk_b, rst_n, input wire [1:0] debug_clk, output logic out_clk,
    input logic a_valid_i, output logic a_ready_o, input logic [W-1:0] a_data_i,
    input logic [3:0] a_opcode_i, output logic b_valid_o, input logic b_ready_i,
    output logic [0:3][7:0] b_payload_o, output logic b_opcode_o,
    input logic c_valid_i, input logic c_ready_i, output logic c_data_o,
    input logic [1:0] d_valid_i, output logic in_valid, input logic out_valid,
    input logic [SIZE-1:0] mystery, input foo_t opaque, input logic scratch [0:1],
    input bit start, output bit grant, input int code, inout tri pad, input logic invalid_i
);
endmodule
"""


def snapshot(root):
    return {p.relative_to(root): (p.stat().st_mtime_ns,
            hashlib.sha256(p.read_bytes()).digest() if p.is_file() else None)
            for p in root.rglob("*")}


def index(rows):
    return {p["name"]: p for p in rows}


class BindTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix="bind-")
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.root = Path(cls.tmp.name)
        cls.project = cls.root / "多路 工程"
        src = cls.root / "dual.sv"
        src.write_text(DUAL, encoding="utf8")
        subprocess.run([SVUT, "-f", src, "-o", cls.project], cwd=cls.root, timeout=20,
                       check=True, stdout=subprocess.DEVNULL)
        # Analysis must not reparse the RTL or trust stale external files.
        src.write_text("not SystemVerilog", encoding="utf8")
        cls.state = json.loads((cls.project / STATE).read_bytes())

    def invoke(self, *args, bad=False):
        before = snapshot(self.root)
        result = subprocess.run([SVUT, "bind", *args], cwd=self.root, capture_output=True,
                                encoding="utf8", timeout=15)
        self.assertEqual(before, snapshot(self.root), "bind changed its input tree")
        self.assertEqual(result.returncode, 2 if bad else 0, result)
        if bad:
            self.assertEqual(result.stdout, "")
            self.assertIn("[ERROR] bind:", result.stderr)
            return result.stderr
        self.assertEqual(result.stderr, "")
        return result.stdout

    def bind(self, config=None, bad=False):
        args = [self.project]
        if config is not None:
            path = self.root / "选择 1.json"
            path.write_text(config if isinstance(config, str) else json.dumps(config), encoding="utf8")
            args.extend(["--bindings", path])
        result = self.invoke(*args, bad=bad)
        return result if bad else json.loads(result)

    def fixture(self, ports, **fields):
        folder = self.root / "snapshot"
        folder.mkdir(exist_ok=True)
        pins = [dict(name=n, direction=d, text=f"{d} {t} {n}") for n, d, t in ports]
        doc = dict(dut=dict(module="fixture", ports=pins, **fields))
        (folder / STATE).write_text(json.dumps(doc), encoding="utf8")
        return json.loads(self.invoke(folder))

    def test_i02_multiple_clocks(self):
        report = self.bind()
        self.assertEqual(report["report"], "svut.bind.v1")
        self.assertEqual(report["module"], "dual")
        self.assertEqual(report["clock"]["status"], "ambiguous")
        self.assertTrue(report["clock"]["requires_confirmation"])
        self.assertIsNone(report["clock"]["selected"])
        c = report["clock"]["candidates"]
        self.assertEqual([p["port"] for p in c], ["clk_a", "clk_b"])
        self.assertEqual([p["source"] for p in c], ["state", "name"])
        self.assertEqual(c[0]["edge"], "posedge")
        self.assertEqual(c[0]["edge_source"], "template_default")
        r = report["reset"]["selected"]
        self.assertEqual((r["port"], r["polarity"], r["polarity_source"]), ("rst_n", "low", "name"))
        self.assertEqual(report["reset"]["status"], "suggested")
        self.assertEqual(report, self.bind(report))  # saving a hint must never confirm it

    def test_i02_timing_sources(self):
        r = self.fixture([("tick", "input", "bit"), ("reset", "input", "logic"),
                          ("rst_ni", "input", "logic"), ("alarm", "output", "logic")],
                         clk_name="tick", has_clk_port=True)
        self.assertEqual(r["clock"]["selected"]["source"], "state")
        self.assertFalse(r["clock"]["selected"]["name_match"])
        self.assertEqual(r["reset"]["status"], "ambiguous")
        self.assertIsNone(r["reset"]["selected"])
        self.assertEqual([(p["port"], p["polarity"], p["polarity_source"]) for p in r["reset"]["candidates"]],
                         [("reset", "high", "default"), ("rst_ni", "low", "name")])
        r = self.fixture([("clk", "input", "logic [BAD:0]"), ("rst_n", "inout", "tri")],
                         has_clk_port=False, clk_name="tb_clk", has_rst_port=False, rst_name="tb_rst_n")
        for key in ("clock", "reset"):
            self.assertEqual(r[key]["status"], "missing")
            self.assertIsNone(r[key]["selected"])
        mixed = self.fixture([("clk_rst", "input", "logic")])
        for key in ("clock", "reset"):
            self.assertEqual(mixed[key]["status"], "ambiguous")

    def test_i02_save_restore(self):
        manual = dict(clock=dict(port="clk_b", edge="negedge"),
                      reset=dict(port="rst_n", polarity="high"))
        report = self.bind(manual)
        for key, opt in (("clock", "edge"), ("reset", "polarity")):
            item = report[key]
            self.assertEqual(item["status"], "confirmed")
            self.assertFalse(item["requires_confirmation"])
            self.assertEqual(item["selected"]["port"], manual[key]["port"])
            self.assertEqual(item["selected"][opt], manual[key][opt])
            self.assertEqual(item["selected"][opt+"_source"], "user")
        self.assertEqual(report, self.bind(report["bindings"]))
        self.assertEqual(report, self.bind(report))
        self.assertIsNone(self.bind()["clock"]["selected"])
        renamed = self.bind({"clock": {"port": "start"}})["clock"]["selected"]
        self.assertEqual((renamed["source"], renamed["edge_source"]), ("user", "template_default"))

    def test_i02_reject(self):
        for bad in ({"clock": {"port": p}} for p in ("absent", "out_clk", "debug_clk", "opaque", "pad")):
            with self.subTest(bad=bad):
                self.bind(bad, bad=True)
        for bad in ({"reset": {"port": "rst_n", "polarity": "negative"}},
                    {"clock": {"port": "clk_a", "edge": "both"}},
                    {"clock": {"port": "clk_a"}, "reset": {"port": "clk_a"}},
                    {"schema": 2}, {"module": "different"}, {"clock": None},
                    {"clock": {"port": "clk_a", "egge": "posedge"}},
                    '{"clock":{"port":"clk_a","port":"clk_b"}}', '{', '[]'):
            with self.subTest(bad=bad):
                self.bind(bad, bad=True)

    def test_i03_grouping(self):
        report = self.bind()
        channels = index(report["channels"])
        self.assertEqual(channels["a"], dict(name="a", direction="input", valid="a_valid_i",
                         ready="a_ready_o", opcode=["a_opcode_i"], payload=["a_data_i"]))
        self.assertEqual(channels["b"], dict(name="b", direction="output", valid="b_valid_o",
                         ready="b_ready_i", opcode=[], payload=["b_payload_o"]))
        self.assertIsNone(channels["c"]["ready"])
        pins = index(report["ports"])
        self.assertEqual(len(pins), len(self.state["dut"]["ports"]))
        for name in ("c_ready_i", "c_data_o", "in_valid", "out_valid", "invalid_i", "d_valid_i",
                     "pad", "b_opcode_o", "debug_clk", "out_clk"):
            self.assertEqual(pins[name]["role"], "unknown", name)
            self.assertIsNone(pins[name]["channel"])
        self.assertEqual(pins["a_data_i"]["width"], 17)
        self.assertEqual(pins["a_data_i"]["width_source"], "parameter_default")
        self.assertEqual(pins["b_payload_o"]["width"], 32)
        self.assertEqual(pins["code"]["width"], 32)
        for name in ("mystery", "opaque", "scratch"):
            self.assertIsNone(pins[name]["width"])
            self.assertEqual(pins[name]["width_source"], "unresolved")
        self.assertEqual(pins["opaque"]["text"], "input foo_t opaque")

    def test_i03_names_and_ranges(self):
        r = self.fixture([("s_axis_tvalid", "input", "logic"), ("s_axis_tready", "output", "wire"),
                          ("s_axis_tdata", "input", "logic signed [0:15]"),
                          ("mAxisTvalid", "output", "logic"), ("mAxisTready", "input", "logic"),
                          ("mAxisTdata", "output", "logic [UNRESOLVED-1:0]"),
                          ("data_valid", "input", "logic"), ("data_ready", "output", "logic"),
                          ("valid0", "input", "bit"), ("ready0", "output", "bit"),
                          ("valid1", "input", "bit"), ("ready1", "output", "bit"),
                          ("rd_valid", "input", "logic"), ("rd_vld", "input", "logic"),
                          ("rd_ready", "output", "logic"), ("large", "input", "logic [65535:0][65535:0]"),
                          ("x_valid", "input", "custom_t"), ("data", "input", "byte")])
        channels = index(r["channels"])
        self.assertEqual(channels["s_axis"]["payload"], ["s_axis_tdata"])
        self.assertEqual(channels["m_axis"]["ready"], "mAxisTready")
        self.assertEqual(channels["data"]["valid"], "data_valid")
        for n in ("0", "1"):
            self.assertEqual(channels[n]["ready"], "ready" + n)
        pins = index(r["ports"])
        self.assertEqual(pins["s_axis_tdata"]["width"], 16)
        self.assertEqual(pins["data"]["width"], 8)
        for name in ("large", "x_valid", "mAxisTdata"):
            self.assertIsNone(pins[name]["width"])
        for name in ("rd_valid", "rd_vld", "rd_ready", "x_valid"):
            self.assertEqual(pins[name]["role"], "unknown")

    def test_i03_stream_directions(self):
        r = self.fixture([("s0_valid_i", "input", "logic"), ("s0_ready_o", "output", "logic"),
                          ("s0_data_i", "input", "logic [7:0]"),
                          ("s1_valid_o", "output", "logic"), ("s1_ready_i", "input", "logic"),
                          ("s1_data_o", "output", "logic [7:0]"),
                          ("in_valid", "input", "bit"), ("in_ready", "output", "bit"),
                          ("out_valid", "output", "bit"), ("out_ready", "input", "bit"),
                          ("valid_i", "input", "bit"), ("ready_o", "output", "bit"),
                          ("data_a_i", "input", "logic"), ("data_b_i", "input", "logic"),
                          ("valid_o", "output", "bit"), ("ready_i", "input", "bit"),
                          ("result_o", "output", "logic")])
        groups = index(r["channels"])
        self.assertEqual(set(groups), {"s0", "s1", "in", "out", "input", "output"})
        self.assertEqual(groups["s0"]["payload"], ["s0_data_i"])
        self.assertEqual(groups["s1"]["payload"], ["s1_data_o"])
        self.assertEqual(groups["in"]["ready"], "in_ready")
        self.assertEqual(groups["out"]["ready"], "out_ready")
        self.assertEqual(groups["input"]["payload"], ["data_a_i", "data_b_i"])
        self.assertEqual(groups["output"]["payload"], ["result_o"])

    def test_i03_override(self):
        edits = {"start": {"role": "valid", "channel": "user0"},
                 "grant": {"role": "ready", "channel": "user0"},
                 "code": {"role": "opcode", "channel": "user0"},
                 "opaque": {"role": "payload", "channel": "user0"},
                 "a_ready_o": {"role": "unknown"}}
        report = self.bind({"ports": edits})
        self.assertEqual(report, self.bind(report["bindings"]))
        pins = index(report["ports"])
        channels = index(report["channels"])
        self.assertEqual(channels["user0"], dict(name="user0", direction="input",
                         valid="start", ready="grant", opcode=["code"], payload=["opaque"]))
        self.assertIsNone(pins["opaque"]["width"])
        self.assertIsNone(channels["a"]["ready"])
        for name in edits:
            self.assertEqual(pins[name]["source"], "user")
        self.assertEqual(pins["opaque"]["channel_source"], "user")

    def test_i03_reject(self):
        for labels in ({"absent": {"role": "ready"}}, {"grant": {"role": "bad"}},
                       {"pad": {"role": "valid"}}, {"a_data_i": {"role": "valid"}},
                       {"opaque": {"role": "ready"}}, {"grant": {"role": "opcode"}},
                       {"start": {"role": "ready", "channel": "a"}},
                       {"start": {"role": "valid", "channel": "bad name"}},
                       {"start": {"role": "valid", "channel": "a"}, "a_valid_i": {"role": "valid"}},
                       {"start": {"role": "payload", "width": 1}}):
            with self.subTest(labels=labels):
                self.bind({"ports": labels}, bad=True)
        self.bind({"clock": {"port": "start"}, "ports": {"start": {"role": "valid"}}}, bad=True)

    def test_bad_args_or_state(self):
        for args in ((), (self.project, "--bindings"), (self.project, "--other", "file"),
                     (self.project, "--bindings", "none"), (self.root / "not-found",)):
            self.invoke(*args, bad=True)
        self.assertIn("svut bind PROJECT", self.invoke("--help"))
        project = self.root / "broken"
        project.mkdir()
        for content in ('{}', '{"dut":1,"dut":2}', '{"dut":{"module":"m","ports":null}}',
                        '{"dut":{"module":"m","ports":[{"name":"a","direction":"input","text":"output logic a"}]}}'):
            (project / STATE).write_text(content, encoding="utf8")
            self.invoke(project, bad=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
