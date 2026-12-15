import unittest
from pathlib import Path
from unittest.mock import patch

from core.output import commit
import test_generator


class Update(unittest.TestCase):
    setUp = test_generator.Project.setUp
    generate = test_generator.Project.generate

    def test_update(self):
        self.generate('--in-ready','in_ready')
        rm = self.out/'tb/env/dut_rm.sv'
        rm.write_text(rm.read_text(encoding='utf8').replace('// USER_CODE_END: rm0',
            'exp_txn.dout = in_txn.din;\n        // USER_CODE_END: rm0'),encoding='utf8')
        stamps = {p:p.stat().st_mtime_ns for p in self.out.rglob('*') if p.is_file()}
        self.assertIn('Written: 0',self.generate('--update'))
        self.assertTrue(all(p.stat().st_mtime_ns==t for p,t in stamps.items()))
        self.rtl.write_text(self.rtl.read_text().replace('] dout','] extra, dout'))
        self.assertIn('extra',self.generate('--update','--dry-run'))
        self.assertNotIn('extra',rm.read_text(encoding='utf8'))
        self.generate('--update')
        result=rm.read_text(encoding='utf8')
        self.assertIn('exp_txn.dout = in_txn.din;',result)
        self.assertIn('exp_txn.extra',result)
        self.assertIn('vif.mon_cb.in_ready',(rm.parent/'dut_protocol.sv').read_text(encoding='utf8'))
        rm.write_text(result+'// manual',encoding='utf8')
        self.rtl.write_text(self.rtl.read_text().replace('extra','extra2'))
        self.generate('--update',rc=1)
        self.assertNotIn('extra2',rm.read_text(encoding='utf8'))
        self.generate('--force')
        self.assertTrue(any('manual' in p.read_text(encoding='utf8') for p in self.out.glob('.ut-backup-*/tb/env/dut_rm.sv')))

    def test_restore(self):
        self.out.mkdir()
        path = self.out/'a'
        path.write_text('before')
        replace = Path.replace
        def broken(src,dst):
            if dst.name=='b':
                raise OSError('injected')
            return replace(src,dst)
        with patch.object(Path,'replace',broken),self.assertRaises(OSError):
            commit(self.out,dict(a='after',b='other'))
        self.assertEqual(path.read_text(),'before')
        self.assertFalse((self.out/'b').exists())

    def test_invalid(self):
        for args in [['--in-ready','din'],['--in-stall','absent'],['--out-ready','out_ready','--out-stall','in_valid'],
                     ['--in-ready','out_ready'],['--in-ready','in_ready','--in-stall','out_valid']]:
            self.generate(*args,rc=1)
            self.assertFalse(self.out.exists())

    def test_freeze(self):
        self.generate('--out-stall','out_ready','--freeze','in_ready')
        sv=(self.out/'tb/env/dut_protocol.sv').read_text(encoding='utf8')
        self.assertIn("ELASTIC = 0",sv)
        self.assertIn("(vif.mon_cb.in_ready === 1'b0) && (vif.mon_cb.out_ready === 1'b0)",sv)
        self.assertIn('vif.drv_cb.out_ready <= !ready;',sv)

    def test_migrate(self):
        from core.migrate import migrate
        from contextlib import redirect_stdout
        import io
        self.generate()
        legacy=self.root/'legacy'
        self.out.rename(legacy)
        self.generate()
        key='tb/env/dut_rm.sv'
        old=(legacy/key).read_text(encoding='utf8')
        old=old.replace('// USER_CODE_BEGIN: rm0','exp_txn.check_dout = 1;').replace('// USER_CODE_END: rm0','')
        (legacy/key).write_text(old,encoding='utf8')
        with redirect_stdout(io.StringIO()):
            migrate(legacy,self.out)
            self.assertNotIn('exp_txn.check_dout = 1;', (self.out/key).read_text(encoding='utf8'))
            migrate(legacy,self.out,True)
        self.assertIn('exp_txn.check_dout = 1;', (self.out/key).read_text(encoding='utf8'))
        self.assertEqual(old,(legacy/key).read_text(encoding='utf8'))
