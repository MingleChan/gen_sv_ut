import importlib.util
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from examples.build import build, MODELS
from test_generator import ROOT

@unittest.skipUnless(importlib.util.find_spec('pyslang'),'optional pyslang not installed')
class Lint(unittest.TestCase):
    def check(self, dest):
        result=subprocess.run([sys.executable,ROOT/'benchmarks/lint.py'],cwd=dest/'sim',capture_output=True)
        self.assertEqual(result.returncode,0,result.stderr.decode(errors='replace'))

    def test_examples(self):
        for name in MODELS:
            with self.subTest(name=name), tempfile.TemporaryDirectory() as tmp:
                dest=Path(tmp)/'ut'
                build(name,dest)
                self.check(dest)

    def test_types(self):
        for rtl in [
            'module dut(input clk,rst_n,input logic signed [7:0] a,b, output logic signed [8:0] y); assign y=a+b; endmodule',
            'module dut(input clk,rst_n,input logic [3:0] a [0:1][0:1], output logic [3:0] y [0:1][0:1]); assign y=a; endmodule',
            'module dut(input clk,rst_n,inout tri [7:0] io, output logic y); assign y=io[0]; endmodule',
            'package kinds; typedef enum logic {ADD,SUB} op_t; typedef struct packed {logic [7:0] a,b;} pair_t; endpackage\nmodule dut import kinds::*; (input clk,rst_n, input op_t op, input pair_t val, output logic [7:0] y); assign y=op==ADD?val.a+val.b:val.a-val.b; endmodule',
            '`define WIDTH(a,b) ((a)+(b))\nmodule dut #(parameter W=2)(input clk,rst_n,input logic [`WIDTH(W,2)-1:0] data,output logic [W-1:0] q);assign q=data[W-1:0];endmodule',
            'module dut(input logic [7:0] a, b, output logic [7:0] sum, output logic carry); assign {carry,sum}=a+b; endmodule',
        ]:
            with self.subTest(rtl=rtl), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp)/'dut.sv'
                path.write_text(rtl)
                dest=path.parent/'ut'
                subprocess.run([sys.executable,ROOT/'gen_sv_ut.py','-f',path,'-m','dut','-o',dest],
                               check=True,stdout=subprocess.DEVNULL)
                self.check(dest)
