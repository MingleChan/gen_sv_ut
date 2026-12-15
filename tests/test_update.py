import unittest
from pathlib import Path
from unittest.mock import patch

from core.output import commit
import test_generator


class Update(unittest.TestCase):
    setUp = test_generator.Project.setUp
    generate = test_generator.Project.generate

    def test_update(self):
        self.generate()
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
        rm.write_text(result+'// manual',encoding='utf8')
        self.rtl.write_text(self.rtl.read_text().replace('extra','extra2'))
        self.generate('--update',rc=1)
        self.assertNotIn('extra2',rm.read_text(encoding='utf8'))
        self.generate('--force')
        self.assertTrue(any('manual' in p.read_text(encoding='utf8') for p in self.out.glob('.ut-backup-*/tb/env/dut_rm.sv')))

    def test_protected_hooks(self):
        self.generate()
        for rel, name in [('env/dut_txn','constraints'), ('env/dut_txn','randomize'),
                          ('sva/dut_sva','assertions')]:
            path = self.out/'tb'/(rel+'.sv')
            marker = '// USER_CODE_BEGIN: '+name
            path.write_text(path.read_text(encoding='utf8').replace(marker, marker+'\n    // custom '+name),encoding='utf8')
        self.rtl.write_text(self.rtl.read_text().replace('] dout','] extra, dout'))
        self.generate('--update')
        for rel in ['env/dut_txn','sva/dut_sva']:
            result = (self.out/'tb'/(rel+'.sv')).read_text(encoding='utf8')
            self.assertIn('extra',result)
            self.assertIn('// custom',result)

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

    def test_fixed_latency(self):
        self.generate()
        env = self.out/'tb/env'
        monitor = (env/'dut_monitor.sv').read_text(encoding='utf8')
        self.assertIn('due[tick + latencies[k][b]].push_back(k)', monitor)
        self.assertIn('due.delete(tick);', monitor)
        self.assertIn('due[tick + delay]', (env/'dut_rm.sv').read_text(encoding='utf8'))
        driver = (env/'dut_driver.sv').read_text(encoding='utf8')
        self.assertIn('drive_payload(txn);\n        @(vif.mon_cb);\n    endtask', driver)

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
