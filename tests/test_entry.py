import contextlib
import io
import tempfile
import unittest
from pathlib import Path

from core.parser import SvRtlParser
from gen_sv_ut import main
from gui import config


class Entry(unittest.TestCase):
    def test_only_file(self):
        with tempfile.TemporaryDirectory() as tmp, contextlib.chdir(tmp), contextlib.redirect_stdout(io.StringIO()):
            source = Path('bundle.sv')
            source.write_text('module leaf(input a); endmodule\n'
                              'module main(input clk, output y); leaf #(.X((1))) u(clk); endmodule')
            self.assertEqual(main(['-f', str(source)]), 0)
            path = Path('ut_main')
            self.assertFalse(config.config_path(path).exists())
            self.assertEqual(config.load(path)['dut']['module'], 'main')
            self.assertEqual(main(['-f', str(source), '--update']), 0)

    def test_selection(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)/'chip.sv'
            rtl = 'module a(input a); initial $display("module b endmodule"); endmodule\n'
            p.write_text(rtl+'// module chip\n'+'`ifdef EXTRA\nmodule b(input b); endmodule\n`endif\n')
            self.assertEqual(SvRtlParser.parse_file(p).module_name, 'a')
            with self.assertRaisesRegex(RuntimeError, '-m .*a, b'):
                SvRtlParser.parse_file(p, defines=['EXTRA'])
            p.write_text(rtl+'module chip(input clk); endmodule')
            self.assertEqual(SvRtlParser.parse_file(p).module_name, 'chip')
            self.assertEqual(SvRtlParser.parse_file(p, 'a').module_name, 'a')
