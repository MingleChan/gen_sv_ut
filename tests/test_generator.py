import contextlib
import io
import tempfile
import unittest
from pathlib import Path

import gen_sv_ut as g

ROOT = Path(__file__).resolve().parents[1]

class Project(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.out = self.root/'ut'
        self.rtl = self.root/'increment.sv'
        self.rtl.write_bytes((ROOT/'examples/increment.sv').read_bytes())

    def generate(self, *args, rc=0):
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
            result = g.main(['-f',str(self.rtl),'-m','increment','-o',str(self.out),*args])
        self.assertEqual(result,rc,buf.getvalue())
        return buf.getvalue()

    def test_default(self):
        self.generate()
        for tpl in (ROOT/'templates').rglob('*.tpl'):
            dest = self.out/tpl.relative_to(ROOT/'templates').with_suffix('')
            self.assertNotIn('@@',dest.read_text(encoding='utf8'))
        self.generate(rc=1)
        self.generate('--force')
        dut = g.SvRtlParser.parse_file(self.rtl,'increment')
        self.assertEqual((dut.clk_name,dut.rst_name,dut.rst_pol),('clk','rst_n','low'))
        self.assertEqual(len(dut.ports),5)

    def test_macro_array(self):
        (self.root/'w.svh').write_text('`define W 16\n')
        self.rtl.write_text("""`include "w.svh"
`ifdef USE
module increment(input wire logic signed [`W-1:0] a [0:1][0:2], b [0:2], inout tri io, output logic y); endmodule
`endif""")
        dut = g.SvRtlParser.parse_file(self.rtl,'increment',defines=['USE'])
        a,b,pad,y = dut.ports
        self.assertTrue(a.is_signed and b.is_signed)
        self.assertEqual(len(a.unpacked_dim_list),2)
        self.assertEqual(b.packed_dim,'[16-1:0]')
        self.assertEqual(pad.direction,'inout')
        self.generate('-D','USE')

    def test_legacy(self):
        self.rtl.write_text('module increment(a,b); parameter W=8; localparam N=W+1; input [N-1:0] a; output b; reg b; endmodule')
        dut = g.SvRtlParser.parse_file(self.rtl,'increment')
        self.assertEqual([p.name for p in dut.params],['W','N'])
        self.assertEqual([p.name for p in dut.ports],['a','b'])

    def test_template(self):
        tpl = '@@FOR p IN ports@@@@IF p.ok@@@@p.name@@@@ENDIF@@@@ENDFOR@@@@IFNOT off@@!@@ENDIF@@'
        self.assertEqual(g.TemplateEngine.render_text(tpl,{},self.rtl,{'ports':[dict(ok=True,name='a'),dict(ok=False)]}),'a!')
        with self.assertRaises(RuntimeError):
            g.TemplateEngine.render_text('@@MISSING@@',{},self.rtl)
