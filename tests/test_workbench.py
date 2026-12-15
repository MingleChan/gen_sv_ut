import os
import unittest
from unittest.mock import patch

import test_generator


class Views(unittest.TestCase):
    def test_timing(self):
        from gui.workbench import timing
        text, warns = timing([dict(name='A', beats='3', lat='1 4'), dict(name='B',beats='1',lat='3')])
        self.assertIn('1 4', text)
        self.assertTrue(any('早于' in w for w in warns))
        self.assertTrue(any('同拍' in w for w in warns))
        self.assertFalse(timing([dict(name='A',beats='1',lat='2 2')])[1])


@unittest.skipUnless(os.environ.get("UT_TEST_TK"),"set UT_TEST_TK=1 on a desktop")
class Desktop(unittest.TestCase):
    setUp = test_generator.Project.setUp
    generate = test_generator.Project.generate

    def test_window(self):
        import tkinter as tk
        from tkinter import ttk
        from gui import app, config
        self.generate()
        root = tk.Tk()
        root.withdraw()
        self.addCleanup(root.destroy)
        errors = []
        root.report_callback_exception = lambda _,ex,tb:errors.append(ex)
        app.setup_fonts(root)
        win = app.App(root,self.out,config.load(self.out))
        self.addCleanup(win.runner.stop)
        root.update()
        self.assertEqual(len(win.port_tree.get_children()),6)
        def walk(parent):
            for child in parent.winfo_children():
                yield child
                yield from walk(child)
        win.port_tree.selection_set([i for i in win.port_tree.get_children() if win.port_tree.set(i,'名称')=='din'])
        next(w for w in walk(root) if isinstance(w,ttk.Button) and w['text']=='加入激励表').invoke()
        self.assertEqual(win.t_stim.get_data()[0]['sig'],'din')
        win.undo()
        self.assertFalse(win.t_stim.rows)
        win.undo(True)
        self.assertEqual(len(win.t_stim.rows),1)
        win.t_instr.set_data([dict(name="ALU",beats="1",lat="2",cond="in_valid")])
        win.t_case.add_row(dict(name="demo",kind="ALU"))
        win.edit_rm(win.t_case.rows[-1])
        root.update()
        next(w for w in walk(root) if isinstance(w,ttk.Checkbutton) and w['text']=='深色').invoke()
        self.assertTrue(win.popups.dark)
        win.popups.close_all()
        win.toggle_output()
        win.toggle_output()
        log = self.out/'sim/log/regress_summary.log'
        log.parent.mkdir(exist_ok=True)
        log.write_text("  tc_demo       SEED=5       : TIMEOUT\n")
        win.refresh_results()
        tree = win.result_tree
        tree.selection_set(tree.get_children())
        self.assertEqual(tree.set(tree.selection()[0],"结果"),"TIMEOUT")
        with patch.object(win.runner,"start") as start:
            next(w for w in walk(root) if isinstance(w,ttk.Button) and w['text']=='调试选中项').invoke()
            self.assertEqual(start.call_args.args[1:],("all","tc_demo","5","","debug"))
        with patch('tkinter.messagebox.showerror',side_effect=AssertionError):
            win.preview()
            root.update()
            win.on_generate()
        self.assertTrue(config.config_path(self.out).exists())
        self.assertIn('ALU', (self.out/'tb/env/dut_protocol.sv').read_text(encoding="utf8"))
        import io
        import time
        with patch("gui.runner.subprocess.Popen") as start:
            start.return_value.stdout = io.StringIO("simulated\n")
            start.return_value.wait.return_value = 0
            next(w for w in walk(root) if isinstance(w,ttk.Button) and w['text']=='全部回归').invoke()
            cmd = start.call_args.args[0]
            self.assertIn("REGRESS_SEEDS=101 102 103 104 105",cmd)
            self.assertIn("tc_demo",next(k for k in cmd if k.startswith("REGRESS_TCS=")))
            deadline = time.monotonic()+2
            while win.runner.proc is not None and time.monotonic()<deadline:
                root.update()
            self.assertIsNone(win.runner.proc)
        self.assertFalse(errors,errors)
