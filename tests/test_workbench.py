import os
import unittest
from unittest.mock import patch

import test_generator


class Views(unittest.TestCase):
    def test_no_inferred_output_conflicts(self):
        from gui.timing import timing
        a=dict(name="A",beats="1",lat="2",cond="beat.beat_valid && opcode_i == 1'b0")
        b=dict(a,name="B",cond="beat.beat_valid && opcode_i == 1'b1")
        self.assertFalse(timing([a,b])[1])
        self.assertFalse(timing([a,dict(b,lat="1")])[1])
        self.assertFalse(timing([a,dict(b,cond="opcode_i == 1 || enable")])[1])
        self.assertFalse(timing([dict(a,cond="flag"),dict(b,cond="!flag")])[1])

    def test_log(self):
        from gui.diagnostics import issues
        rows=list(issues(["[SCB MISMATCH][ch=ADD] RM txn_id=71 (@ 0)",
                          "Trigger Input Snapshot : { a=1 b=3 }",
                          "[DIFF] result_o      | EXP: 0x104 | ACT: 0x004",
                          "ERROR: ../tb/tests/a.sv:42 wrong field"]))
        self.assertEqual(rows[0],("ADD  #71","result_o","0x104","0x004","{ a=1 b=3 }",2))
        self.assertEqual(rows[1][1:3],("../tb/tests/a.sv","42"))
        self.assertEqual(rows[1][-1],3)

    def test_width(self):
        from gui.helpers import bits
        self.assertEqual(bits(dict(text="input [W-1:0] d [0:3]"),{"W":"16"}),64)
        self.assertIsNone(bits(dict(text="input [UNKNOWN:0] d"),{}))

    def test_timing(self):
        from gui.workbench import timing
        text, warns = timing([dict(name='A', beats='3', lat='1 4'), dict(name='B',beats='1',lat='3')])
        self.assertIn('1 4', text)
        self.assertTrue(any('早于' in w for w in warns))
        self.assertFalse(any('同拍' in w for w in warns))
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
            before = {p: p.read_bytes() for p in self.out.rglob("*.sv")}
            win.preview()
            root.update()
            self.assertEqual({p: p.read_bytes() for p in self.out.rglob("*.sv")}, before)
            win.on_generate()
        self.assertTrue(config.config_path(self.out).exists())
        self.assertIn('ALU', (self.out/'tb/env/dut_protocol.sv').read_text(encoding="utf8"))
        import io
        import time
        spin = next(w for w in walk(root) if isinstance(w, ttk.Spinbox) and str(w["to"]) in ("64", "64.0"))
        spin.set("3")
        with patch("gui.runner.subprocess.Popen") as start:
            start.return_value.stdout = io.StringIO("simulated\n")
            start.return_value.wait.return_value = 0
            next(w for w in walk(root) if isinstance(w,ttk.Button) and w['text']=='全部回归').invoke()
            cmd = start.call_args.args[0]
            self.assertIn("REGRESS_JOBS=3",cmd)
            self.assertIn("REGRESS_SEEDS=101 102 103 104 105",cmd)
            self.assertIn("tc_demo",next(k for k in cmd if k.startswith("REGRESS_TCS=")))
            deadline = time.monotonic()+2
            while win.runner.proc is not None and time.monotonic()<deadline:
                root.update()
            self.assertIsNone(win.runner.proc)
        win.outputs.select_view("终端")
        self.assertEqual(len(win.outputs.panes()),1)
        win.outputs.select_view("双栏")
        self.assertEqual(len(win.outputs.panes()),2)
        log.write_text("  tc_demo SEED=6 : FAIL\n  tc_demo SEED=7 : PASS\n  tc_demo SEED=8 : ERROR\n")
        win.refresh_results()
        with patch.object(win.runner,"start") as cmd:
            next(w for w in walk(root) if isinstance(w,ttk.Button) and w['text']=='重跑失败项').invoke()
            self.assertEqual(cmd.call_args.args[2:4],('tc_demo','6'))
            win.next_retry()
            self.assertEqual(cmd.call_args.args[2:4],('tc_demo','8'))
            self.assertEqual(cmd.call_count,2)
        from gui.desk import theme
        theme(win,True)
        theme(win,False)
        win.search_ports("d*")
        self.assertEqual(len(win.port_tree.get_children()),2)
        win.search_ports("")
        self.assertEqual(len(win.port_tree.get_children()),6)
        win.tabs.select(1)
        root.update()
        win.timeline.offset.set('1')
        self.assertTrue(win.timeline.events)
        win.t_instr.tree.selection_set(win.t_instr.rows[0].id)
        win.t_instr.duplicate()
        win.t_instr.finish()
        self.assertEqual(len(win.t_instr.rows),2)
        win.t_instr.delete()
        self.assertEqual(len(win.t_instr.rows),1)
        win.popups.search_project(win.out_dir,"dout")
        win.popups.show_source(self.rtl,needle="din")
        win.issues.feed("[SCB MISMATCH][ch=ALU] RM txn_id=3\n[DIFF] dout | EXP: 0x11 | ACT: 0x01\n")
        win.issues.feed("[make sim 结束, 返回码 1]\n")
        self.assertEqual(win.issues.last[0][:4],("ALU  #3","dout","0x11","0x01"))
        binary=self.out/"sim/uvsim"
        binary.write_bytes(b"mock")
        win.built=win.sources()
        win.binary=win.binary_stamp()
        self.assertTrue(win.current_build())
        with patch.object(win.runner,"start") as start:
            win.run_make("all")
            self.assertEqual(start.call_args.args[1],"sim")
        make=self.out/"sim/Makefile"
        original=make.read_bytes()
        make.write_bytes(original+b"\n# custom\n")
        self.assertIsNone(win.sources())
        make.write_bytes(original)
        self.rtl.write_text(self.rtl.read_text()+"\n// change")
        self.assertFalse(win.current_build())
        with patch.object(win.runner,'start') as start:
            win.run_make("sim")
            self.assertEqual(start.call_args.args[1],"all")
        with patch('tkinter.messagebox.showerror'), patch.object(win.runner,'start') as start:
            win.t_instr.rows[0].vars["lat"].set("-2")
            win.run_make("all")
            start.assert_not_called()
        self.assertFalse(errors,errors)
