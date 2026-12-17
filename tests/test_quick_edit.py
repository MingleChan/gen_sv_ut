import os
import unittest
from unittest.mock import patch

from gui import config, conditions, patcher, signals, sync
import test_generator


class Expressions(unittest.TestCase):
    def test_scope(self):
        names = {"valid", "op"}
        expr = conditions.sampling_expr("beat.valid && (beat.op == 2'h3)", names)
        self.assertEqual(expr, "valid && (op == 2'h3)")
        for invalid in ("beat.beat_valid && valid", "beat.unknown", "txn_id", "beat.op_drv",
                        "valid && check(op)", "valid /* test */", "vif.op"):
            with self.subTest(expr=invalid), self.assertRaises(ValueError):
                conditions.sampling_expr(invalid, names)
        self.assertEqual(conditions.combine([expr, "", expr]), expr)
        self.assertEqual(conditions.combine(["valid", "op"], "||", "ready", "&&"),
                         "(ready) && ((valid) || (op))")
        self.assertEqual(conditions.combine(["valid", "op"], "&&"), "(valid) && (op)")
        with self.assertRaises(ValueError):
            conditions.combine(["", " "])
        handshake = patcher.gen_in_handshake(expr, list(names))
        self.assertIn("vif.mon_cb.valid", handshake)
        self.assertIn("vif.mon_cb.op", handshake)
        self.assertNotIn("beat.", handshake)

    def test_widths(self):
        self.assertEqual(signals.literal(1, 1), "1'b1")
        self.assertEqual(signals.literal(16, 1), "16'd1")
        self.assertEqual(signals.literal(None, 1), "1")
        with self.assertRaises(ValueError):
            signals.literal(2, 4)


@unittest.skipUnless(os.environ.get("UT_TEST_TK"), "requires Tk display")
class QuickEdit(unittest.TestCase):
    generate = test_generator.Project.generate

    def setUp(self):
        import tkinter as tk
        from gui import app
        test_generator.Project.setUp(self)
        self.generate()
        self.root = tk.Tk()
        self.addCleanup(self.root.destroy)
        self.errors = []
        self.root.report_callback_exception = lambda _, ex, tb: self.errors.append(ex)
        app.setup_fonts(self.root)
        self.a = app.App(self.root, self.out, config.load(self.out))
        self.addCleanup(self.a.runner.stop)
        self.root.update()

    def tearDown(self):
        self.assertFalse(self.errors)

    def click(self, tree, iid, key, state=0):
        self.root.update()
        x, y, w, h = tree.bbox(iid, key)
        for event in ("<Button-1>", "<ButtonRelease-1>"):
            tree.event_generate(event, x=x+w//2, y=y+h//2, state=state)
        self.root.update()

    def test_instruction_click_merge_generation(self):
        a = self.a
        a.tabs.select(1)
        t = a.t_instr
        t.set_data([dict(name="A"), dict(name="B", cond="beat.din == 16'd1")])
        r, b = t.rows
        self.click(t.tree, r.id, "cond")
        editor = a.conditions
        self.assertIs(editor.row, r)
        self.click(editor.lists[True].tree, "in_valid", "= 1")
        editor.insert(" && ")
        self.click(editor.lists[True].tree, "din", "= 0")
        self.assertEqual(r.vars["cond"].get(), "in_valid === 1'b1 && din == 16'd0")
        editor.entry.icursor(0)
        editor.insert("!")
        self.assertTrue(r.vars["cond"].get().startswith("!"))
        editor.entry.delete(0, 1)
        self.click(t.tree, b.id, "name", state=4)
        self.assertEqual(len(t.selected()), 2)
        self.assertIsNone(t.editor)
        dlg = conditions.merge_instructions(a)
        dlg.apply()
        self.assertEqual(a.in_cond.get(), "(in_valid === 1'b1 && din == 16'd0) || (din == 16'd1)")
        original = a.in_cond.get()
        a.undo()
        self.assertEqual(a.in_cond.get(), "")
        a.undo(True)
        self.assertEqual(a.in_cond.get(), original)
        with patch("tkinter.messagebox.showerror", side_effect=AssertionError):
            self.assertTrue(a.on_generate())
        text = (self.out/"tb/env/dut_protocol.sv").read_text()
        self.assertIn("vif.mon_cb.din == 16'd1", text)
        self.assertIn("beat.din == 16'd0", text)
        self.assertNotIn("beat.beat.din", text)
        import importlib.util
        if importlib.util.find_spec("pyslang"):
            import subprocess, sys
            subprocess.run([sys.executable, test_generator.ROOT/"benchmarks/lint.py"],
                           cwd=self.out/"sim", check=True)

    def test_sample(self):
        a = self.a
        a.tabs.select(0)
        a.in_cond.set("dout != '0")
        dlg = conditions.SamplingDialog(a, names=["in_valid", "din"])
        dlg.mode.set("&&")
        dlg.choose("in_valid", "低")
        dlg.apply()
        self.assertEqual(a.tabs.index("current"), 0)
        self.assertEqual(a.in_cond.get(), "(dout != '0) && ((in_valid === 1'b0) || (din == 16'd1))")
        a.undo()
        self.assertEqual(a.in_cond.get(), "dout != '0")
        a.tabs.select(1)
        a.conditions.open()
        a.conditions.entry.delete(0, "end")
        self.click(a.conditions.lists[False].tree, "dout", "信号名 · 点击插入")
        self.assertEqual(a.in_cond.get(), "dout")

    def test_quick_stim(self):
        a = self.a
        a.tabs.select(2)
        t = a.t_stim
        t.set_data([dict(sig=n, typ="rand") for n in ("din", "in_valid")])
        a.check()
        before = a.snapshot()
        row = t.rows[0]
        with patch.object(a.timeline, "draw", side_effect=AssertionError):
            self.click(t.tree, row.id, "one")
            a.check()
            self.assertEqual(t.get_data()[0], dict(sig="din", typ="fixed", val="16'd1"))
            self.assertIs(before[2][1], a.snapshot()[2][1])
            self.assertEqual(before[2][0]["val"], "")
            self.click(t.tree, row.id, "rand")
            self.assertEqual(t.get_data()[0]["val"], "")
            a.undo()
            self.assertEqual(t.get_data()[0]["val"], "16'd1")
        self.click(t.tree, t.rows[1].id, "more")
        from gui.widgets import ActionMenu
        menu = next(w for w in t.tree.winfo_children() if isinstance(w, ActionMenu))
        menu.current = next(i for i, (title, _, _) in enumerate(menu.items) if title=="有效率 90%")
        menu.dismiss(True)
        self.assertEqual(t.get_data()[1]["val"], "0:10, 1:90")
        self.click(t.tree, t.rows[0].id, "val")
        self.assertIsNotNone(t.editor)

    def test_overrides(self):
        a = self.a
        row = a.t_case.add_row(dict(name="demo", meta={"inherited_values":{"din":"3"}},
                                    custom=[dict(sig="din", val="3")]))
        a.edit_custom(row)
        win, close = a.popups._popups["custom", id(row)]
        editor = next(w for w in win.winfo_children() if isinstance(w, signals.Overrides))
        view = editor.signals
        self.assertEqual(view.tree.get_children()[0], "din")
        self.click(view.tree, "din", "置 1")
        self.assertEqual(editor.values["din"], "16'd1")
        self.click(view.tree, "din", "当前值")
        editor.field.delete(0, "end")
        editor.field.insert(0, "16'h1234")
        editor.finish()
        self.assertEqual(editor.values["din"], "16'h1234")
        self.click(view.tree, "din", "清除")
        self.assertEqual(editor.values["din"], "3")
        self.click(view.tree, "in_valid", "置 0")
        editor.undo()
        self.assertNotIn("in_valid", editor.values)
        editor.undo(True)
        view.only.set(True)
        view.query.set("valid")
        self.assertEqual(view.tree.get_children(), ("in_valid",))
        close()
        self.assertEqual(a.snapshot()[3][0]["custom"][-1], dict(sig="in_valid", val="1'b0"))

    def test_filter_large_input_list(self):
        names = [f"data_{i}" for i in range(10000)]
        editor = signals.Overrides(self.root, names, {}, [dict(sig="data_9980", val="1")], {})
        view = editor.signals
        self.assertEqual(len(view.tree.get_children()), 100)
        self.assertEqual(view.tree.get_children()[0], "data_9980")
        view.move(1)
        view.query.set("DATA_99")
        self.assertEqual(len(view.matches), 111)
        self.assertEqual(view.page, 0)
        view.only.set(True)
        view.filter()
        self.assertEqual(view.matches, ["data_9980"])
        editor.click("data_9980", "清除")
        self.assertFalse(view.matches)
        editor.undo()
        self.assertEqual(view.matches, ["data_9980"])

    def test_keep_non_conflict_checks(self):
        a = self.a
        a.t_instr.set_data([dict(name="A", lat="1", beats="3"), dict(name="B", lat="1")])
        a.t_case.set_data([dict(name="example", kind="unknown"), dict(name="example")])
        a.t_stim.set_data([dict(sig="din", typ="inside")])
        a.check()
        notes = "\n".join(a.diagnostics)
        for text in ("早于", "重复用例", "核对指令类型", "比对掩码", "不能为空"):
            self.assertIn(text, notes)
        self.assertNotIn("同拍", notes)

    def test_only_registered_tests_and_safe_fallback(self):
        from gui.live import read_changes
        a = self.a
        a.t_case.add_row(dict(name="pending"))
        a.check()
        path = self.out/"tb/tests/tc_sanity.sv"
        path.write_text(path.read_text().replace("`DUT_REGISTER_TEST(tc_sanity)", ""))
        candidate, _, messages = read_changes(self.out, a.cfg, {})
        a.live.apply(candidate, messages)
        self.assertEqual(a._case_tc_names(), ["tc_pending"])
        self.assertEqual(a.run_case.get(), "tc_pending")
        self.assertEqual(a.t_case.rows[0].vars["name"].get(), "pending")

    def test_sanity_only_change(self):
        from gui.live import read_changes
        a = self.a
        path = self.out/"tb/tests/tc_sanity.sv"
        original = path.read_text()
        self.assertEqual(a.run_case.get(), "tc_sanity")
        path.unlink()
        candidate, _, messages = read_changes(self.out, a.cfg, {})
        a.live.apply(candidate, messages)
        self.assertFalse(a.cb_run["values"])
        self.assertFalse(a.run_case.get())
        self.assertTrue(a.btn_run.instate(["disabled"]))
        with patch.object(a.runner, "start") as start:
            a.run_make("all")
            a.regress()
            start.assert_not_called()
        a.save_config()
        cfg = config.load(self.out)
        sync.sync_from_code(self.out, cfg)
        self.assertEqual(cfg["sync_meta"]["builtin_cases"], [])
        path.write_text(original)
        candidate, _, messages = read_changes(self.out, a.cfg, {})
        a.live.apply(candidate, messages)
        self.assertEqual(a.run_case.get(), "tc_sanity")
        self.assertFalse(a.btn_run.instate(["disabled"]))
        path.write_text(original.replace("tc_sanity", "tc_new"))
        candidate, _, messages = read_changes(self.out, a.cfg, {})
        a.live.apply(candidate, messages)
        self.assertEqual(a._case_tc_names(), ["tc_new"])
        self.assertEqual(a.run_case.get(), "tc_new")
