import unittest

from core.parser import SvRtlParser
from gui import config, patcher
import test_generator


class Gui(unittest.TestCase):
    setUp = test_generator.Project.setUp
    generate = test_generator.Project.generate

    def test_flow_preview(self):
        self.generate()
        info=SvRtlParser.parse_file(self.rtl,'elastic')
        cfg=dict(dut=config.dut_to_dict(info),gui=config.default_gui_cfg(),
                 sync_meta=dict(proto_snapshot=dict(in_cond='',instrs=[]),stim_snapshot=[]))
        cfg['gui']['flow']=dict(in_ready='in_ready',out_valid='out_valid',out_ready='out_ready')
        path=self.out/'tb/env/dut_protocol.sv'
        before=path.read_bytes()
        preview={}
        patcher.apply_all(self.out,cfg,preview=preview.update)
        self.assertIn('tb/env/dut_protocol.sv',preview)
        self.assertEqual(path.read_bytes(),before)
        patcher.apply_all(self.out,cfg)
        self.assertIn('vif.mon_cb.in_ready',path.read_text(encoding='utf8'))
        config.save(self.out,cfg)
        self.assertEqual(config.load(self.out)['gui']['flow'],cfg['gui']['flow'])
        self.generate('--update')

    def test_roundtrip(self):
        from gui import sync
        self.generate()
        info = SvRtlParser.parse_file(self.rtl,'elastic')
        cfg = dict(dut=config.dut_to_dict(info),gui=config.default_gui_cfg())
        cfg["gui"].update(in_cond="in_valid", instrs=[
            dict(name="packet", beats="2", lat="2 4",cond="in_valid && din[0]"),
            dict(name="single", beats="1", lat="1",cond="in_valid && !din[0]")],
            stim=[dict(sig="din",typ="inside",val="0,[1:8]")],
            cases=[dict(name="packet",kind="packet",custom=[],rm_code="")])
        patcher.apply_all(self.out,cfg)
        proto = (self.out/'tb/env/dut_protocol.sv').read_text(encoding='utf8')
        rows, cond = sync.parse_protocol_file(proto,*patcher.signal_names(cfg['dut']))
        self.assertEqual([r["name"] for r in rows],["packet","single"])
        self.assertEqual(cond,"in_valid")
        self.assertTrue((self.out/"tb/tests/tc_packet.sv").exists())
        import importlib.util
        if importlib.util.find_spec('pyslang'):
            import subprocess,sys
            subprocess.run([sys.executable,test_generator.ROOT/'benchmarks/lint.py'],cwd=self.out/'sim',check=True)
        cfg["gui"]["cases"]=[]
        patcher.apply_all(self.out,cfg)
        self.assertFalse((self.out/"tb/tests/tc_packet.sv").exists())
