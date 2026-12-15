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
