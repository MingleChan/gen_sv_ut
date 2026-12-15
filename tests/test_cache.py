import os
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
            compile_fast(cmd)
            compile_fast(cmd)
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
