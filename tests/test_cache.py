import runpy
import sys
import unittest
from contextlib import chdir
from pathlib import Path
from unittest.mock import patch

import test_generator


class Cache(unittest.TestCase):
    setUp = test_generator.Project.setUp
    generate = test_generator.Project.generate

    def test_rebuild(self):
        self.generate()
        with chdir(self.out/'sim'), patch('subprocess.run') as run:
            compile_fast = runpy.run_path('uvs_tools.py')['compile_fast']
            exe = Path('uvsim')
            exe.touch(mode=0o755)
            cmd = [sys.executable,'-filelist','../rtl/rtl.f','-filelist','../tb/tb.f']
            compile_fast(cmd + ['-logfile','log/run-1/comp.log'])
            compile_fast(cmd + ['-logfile','log/run-2/comp.log'])
            self.assertEqual(run.call_count,1)
            with Path('../tb/env/dut_txn.sv').open('a') as f:
                f.write('// manual\n')
            compile_fast(cmd)
            compile_fast(cmd+['-define','ENABLE'])
            self.assertEqual(run.call_count,3)
            with self.rtl.open('a') as f:
                f.write('\n`include `VARIABLE\n')
            compile_fast(cmd)
            compile_fast(cmd)
            self.assertEqual(run.call_count,5)
            self.assertFalse(Path('.uvs-key').exists())

    def test_merged_coverage(self):
        self.generate()
        report = runpy.run_path(str(self.out/"sim/uvs_tools.py"))["report"]
        folder = self.out/"sim/log"
        folder.mkdir(exist_ok=True)
        (folder/"regress_summary.log").write_text("tc_a SEED=1 : PASS\nall SEED=2 : PASS\n")
        (folder/"sim_all_2.log").write_text("[TEST_MGR] Running ALL 2 registered testcases sequentially...\n")
        a = folder/"regress_tc_a_1.bins"
        b = folder/"regress_all_2.bins"
        page = folder/"report.html"
        def run():
            report(folder)
            return page.read_text(encoding="utf8")
        def block(mask):
            return f"BEGIN 3\nIN cp_valid 4 {mask}\nOUT cp_word 8 0f\nOUT cp_corner 3 7\nEND\n"
        a.write_text(block(3))
        self.assertIn("总覆盖率 N/A", run())
        b.write_text(block(6))
        self.assertIn("总覆盖率 N/A", run())
        b.write_text(block(6)+block("c"))
        result = run()
        self.assertIn("总覆盖率 83.33%", result)
        self.assertIn("IN 100.00% · OUT 75.00%", result)
        b.write_text(block(3)*2)
        self.assertIn("总覆盖率 66.67%", run())
        b.write_text(block(3)+block(4).replace("cp_valid","cp_other"))
        self.assertIn("总覆盖率 N/A", run())
        b.write_text(block(3)+block(4)[:-4])
        self.assertIn("总覆盖率 N/A", run())
