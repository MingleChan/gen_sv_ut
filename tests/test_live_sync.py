import os
import time
import unittest
from unittest.mock import patch

import test_generator
from gui import config, patcher, sync


PARENT = """
class shared_rm extends dut_rm_pipe #(3);
    virtual function void calc_pipe_expected(dut_txn t, int i, ref dut_txn e);
        e.check_dout = 1'b1;
    endfunction
endclass
class child_rm extends shared_rm;
    function void calc_expected(dut_txn t, ref dut_txn e); e.check_dout = 0; endfunction
endclass
class common_test extends base_test;
    virtual function void customize_txn(input dut_txn tr);
        super . customize_txn ( tr );
        tr . in_valid = 1'b1;
        tr.din = 'hA;
    endfunction
    virtual function void build();
        pkg::child_rm rm;
        super.build();
        $display("env.add_rm(fake, fake)");
        this.env . add_rm (rm, '{"ALU"});
    endfunction
endclass
"""

CHILDREN = """
class tc_one extends common_test;
    `DUT_REGISTER_TEST(tc_one)
endclass
class tc_two extends common_test;
    `DUT_REGISTER_TEST(tc_two)
    virtual function void customize_txn(dut_txn txn);
        super.customize_txn(txn);
        txn.din = 2;
    endfunction
    function void build(); super.build(); endfunction
endclass
"""


class Sources(unittest.TestCase):
    generate = test_generator.Project.generate

    def setUp(self):
        test_generator.Project.setUp(self)
        self.generate()
        self.parent = self.out / "tb/tests/common.sv"
        self.children = self.out / "tb/tests/children.sv"
        self.parent.write_text(PARENT)
        self.children.write_text(CHILDREN)
        self.cfg = config.load(self.out)
        sync.sync_from_code(self.out, self.cfg)

    def test_inherited(self):
        a, b = self.cfg["gui"]["cases"]
        for case in (a, b):
            m = case["meta"]
            self.assertEqual(case["kind"], "ALU")
            self.assertEqual(m["rm_class"], "child_rm")
            self.assertEqual(m["rm_def_class"], "shared_rm")
            self.assertTrue(m["rm_shared"] and m["rm_inherited_from_tc"])
            self.assertEqual(m["rm_fn"], "calc_pipe_expected")
            self.assertEqual(m["rm_param"], 3)
            self.assertIn("check_dout = 1'b1", case["rm_code"])
            self.assertFalse(m["complex_custom"])
            self.assertEqual(m["custom_sources"]["in_valid"]["class"], "common_test")
        self.assertEqual(a["custom"][1]["val"], "'hA")
        self.assertEqual(b["custom"][1]["val"], "2")
        b["custom"][1]["val"] = "7"
        patcher.apply_all(self.out, self.cfg)
        self.assertNotIn("txn.in_valid", self.children.read_text())
        self.assertIn("super.customize_txn(txn)", self.children.read_text())
        self.assertEqual(self.parent.read_text(), PARENT)
        sync.update_snapshot(self.out, self.cfg)
        self.parent.write_text(PARENT.replace("1'b1", "1'b0"))
        sync.sync_from_code(self.out, self.cfg)
        for case in self.cfg["gui"]["cases"]:
            self.assertEqual(case["custom"][0]["val"], "1'b0")
            self.assertIn("check_dout = 1'b0", case["rm_code"])
        self.assertEqual(self.cfg["gui"]["cases"][1]["custom"][1]["val"], "7")
        self.parent.unlink()
        sync.sync_from_code(self.out, self.cfg)
        self.assertFalse(self.cfg["gui"]["cases"][0]["custom"])
        self.assertNotIn("shared_rm", self.cfg["gui"]["cases"][0]["rm_code"])

    def test_override_and_multiple_models(self):
        self.children.write_text(CHILDREN.replace("super.build();", "child_rm r;")
                                 .replace("super.customize_txn(txn);", ""))
        sync.sync_from_code(self.out, self.cfg)
        b = self.cfg["gui"]["cases"][1]
        self.assertEqual(b["custom"], [dict(sig="din", val="2")])
        self.assertFalse(b["meta"]["parent_has_custom"])
        self.assertEqual(b["meta"]["rm_base"], "comb")
        self.children.write_text(CHILDREN.replace("super.build();", "super.build(); env.add_rm(other, '{});")
                                 .replace("txn.din = 2;", "if (flag) txn.din = 2;"))
        sync.sync_from_code(self.out, self.cfg)
        b = self.cfg["gui"]["cases"][1]
        self.assertTrue(b["meta"]["multi_rm"])
        self.assertTrue(b["meta"]["complex_custom"])
        self.assertFalse(b["rm_code"])
        self.assertNotIn(dict(sig="din", val="2"), b["custom"])

    def test_super_order_and_factory(self):
        self.parent.write_text(PARENT.replace("pkg::child_rm rm;", "dut_rm_base rm = create_rm();")
                               .replace("    virtual function void build", """
    virtual function dut_rm_base create_rm();
        child_rm real_rm;
        real_rm = new();
        return real_rm;
    endfunction
    virtual function void build"""))
        self.children.write_text(CHILDREN.replace("super.customize_txn(txn);", "")
                                 .replace("txn.din = 2;", "txn.din = 2; super.customize_txn(txn);"))
        sync.sync_from_code(self.out, self.cfg)
        b = self.cfg["gui"]["cases"][1]
        self.assertEqual(b["meta"]["rm_class"], "child_rm")
        self.assertEqual(dict((x["sig"], x["val"]) for x in b["custom"])["din"], "'hA")

    def test_shared_rm_requires_confirmation(self):
        a, b = self.cfg["gui"]["cases"]
        a["rm_code"] = a["rm_code"].replace("1'b1", "1'b0")
        with self.assertRaises(patcher.PatchError):
            patcher.apply_all(self.out, self.cfg, confirm_shared_rm=lambda *_: False)
        self.assertEqual(self.parent.read_text(), PARENT)
        confirmed = []
        patcher.apply_all(self.out, self.cfg,
                          confirm_shared_rm=lambda *args: confirmed.append(args) or True)
        self.assertEqual(confirmed[0][1], "shared_rm")
        self.assertEqual(set(confirmed[0][3]), {"tc_one", "tc_two"})
        self.assertEqual(a["rm_code"], b["rm_code"])
        self.assertIn("check_dout = 1'b0", self.parent.read_text())

    def test_header_and_builtin_delegation(self):
        header = self.parent.with_suffix(".svh")
        self.parent.rename(header)
        header.write_text(PARENT.replace("calc_pipe_expected", "unused"))
        sync.sync_from_code(self.out, self.cfg)
        a = self.cfg["gui"]["cases"][0]
        self.assertEqual(a["meta"]["rm_def_class"], "child_rm")
        self.assertEqual(a["meta"]["rm_fn"], "calc_expected")
        self.assertEqual(a["meta"]["rm_file"], "tb/tests/common.svh")

    def test_idle_and_incremental_reads(self):
        from gui.live import read_changes
        cache = {}
        with patch("gui.sync._RACY_NS", 0), patch("gui.sync._read_norm", side_effect=AssertionError):
            self.assertIsNone(read_changes(self.out, self.cfg, cache)[0])
        self.parent.write_text(PARENT + "// edit\n")
        cfg, _, _ = read_changes(self.out, self.cfg, cache)
        self.parent.write_text(PARENT.replace("'hA", "'hF"))
        with patch("gui.sync._RACY_NS", 0), patch("gui.sync._read_norm", wraps=sync._read_norm) as read:
            updated, _, _ = read_changes(self.out, cfg, cache)
            read.assert_called_once_with(self.parent)
        self.assertEqual(updated["gui"]["cases"][0]["custom"][1]["val"], "'hF")


@unittest.skipUnless(os.environ.get("UT_TEST_TK"), "set UT_TEST_TK=1 on a desktop")
class Window(unittest.TestCase):
    generate = test_generator.Project.generate

    def setUp(self):
        import tkinter as tk
        from gui import app
        Sources.setUp(self)
        self.tk = tk.Tk()
        self.addCleanup(self.tk.destroy)
        app.setup_fonts(self.tk)
        self.cfg["gui"].update(page=3, split=0.25)
        self.win = app.App(self.tk, self.out, self.cfg)
        self.addCleanup(self.win.runner.stop)
        self.errors = []
        self.tk.report_callback_exception = lambda _, ex, tb: self.errors.append(ex)
        self.tk.update()

    def wait_until(self, predicate):
        deadline = time.monotonic() + 6
        while not predicate() and time.monotonic() < deadline and not self.errors:
            self.tk.update()
            time.sleep(0.01)
        self.assertFalse(self.errors, self.errors)
        self.assertTrue(predicate())

    def test_startup_and_native_grab(self):
        a = self.win
        self.assertEqual(a.tabs.index("current"), 5)
        self.assertGreater(a.v_pane.sashpos(0)/a.v_pane.winfo_height(), .66)
        self.assertIn("+20+20", self.tk.geometry())
        # Like tk_messageBox, a Tcl-only window isn't in Tkinter's widget map.
        self.tk.tk.call("toplevel", ".__tk__messagebox")
        self.tk.update()
        self.tk.tk.call("grab", "set", ".__tk__messagebox")
        try:
            self.assertTrue(a.live.busy())
            a.live.request()
            self.assertFalse(a.live.job)
        finally:
            self.tk.tk.call("destroy", ".__tk__messagebox")
        self.wait_until(lambda: not a.live.manual)

    def test_popup_and_completion(self):
        import tkinter as tk
        from tkinter import ttk
        def walk(parent):
            for child in parent.winfo_children():
                yield child
                yield from walk(child)

        a = self.win
        row = a.t_case.rows[0]
        a.edit_custom(row)
        win = a.popups._popups["custom", id(row)][0]
        bar = next(w for w in walk(win) if isinstance(w, ttk.Scrollbar) and str(w["orient"])=="horizontal")
        for size in ("650x320", "650x620", "570x330"):
            win.geometry(size)
            self.tk.update()
            distance = win.winfo_rooty() + win.winfo_height() - bar.winfo_rooty() - bar.winfo_height()
            self.assertTrue(0 <= distance < 35, distance)
        a.popups.close_all()
        a.edit_rm(row)
        win = a.popups._popups["rm", id(row)][0]
        t = next(w for w in walk(win) if isinstance(w, tk.Text))
        t.focus_force()
        self.tk.update()
        split = next(w for w in walk(win) if isinstance(w, tk.PanedWindow))
        sidebar = next(w for w in walk(split) if isinstance(w, tk.Listbox))
        old_width = sidebar.winfo_width()
        split.sash_place(0, 370, 0)
        self.tk.update()
        self.assertGreater(sidebar.winfo_width(), old_width+50)
        self.assertGreater(t.winfo_width(), 150)
        from gui.widgets import ActionMenu
        def menu():
            return next((w for w in walk(win) if isinstance(w, ActionMenu)), None)

        def enter(value):
            t.delete("1.0", "end")
            t.insert("insert", value)
            self.tk.update()

        def settle():
            self.tk.update()
            time.sleep(.17)
            self.tk.update()

        self.assertFalse(t.bind("<Control-space>"))
        self.assertFalse(t.bind("<Alt-slash>"))
        for start, result in [("exp_txn.check_d", "exp_txn.check_dout"),
                              ("win[3].di", "win[3].din"), ("in_t", "in_txn")]:
            enter(start)
            t.event_generate("<Tab>")
            self.tk.update()
            self.assertEqual(t.get("1.0","end-1c"), result)

        # Fast Tab uses the live buffer even before syntax highlighting or debounce.
        for code, end in [
            ("int local_total;\nlocal_to", "tal"),
            ("function void f(dut_txn src, ref dut_txn dst); dst.check_", "dout"),
            ("win[beat + 1].di", "n"),
            ("`def", "ine"),
            ("`define MAX_BEATS 4\n`MAX_B", "EATS"),
            ("`define MAX_BEATS 4\n`ifdef MAX_B", "EATS"),
            ("$clo", "g2"),
            ("dut_protocol::get_instr_c", "fg"),
        ]:
            enter(code)
            t.event_generate("<Tab>")
            self.tk.update()
            self.assertEqual(t.get("1.0", "end-1c"), code + end)
            t.edit_undo()
            self.tk.update()
            self.assertEqual(t.get("1.0", "end-1c"), code)

        enter("`define CLAMP(x) (x)\n`CLA")
        settle()
        self.assertEqual(menu().items, [("CLAMP", "宏")])
        t.event_generate("<Tab>")
        self.tk.update()
        self.assertEqual(t.get("2.0", "end-1c"), "`CLAMP")
        self.assertIsNone(menu())

        enter("in_txn.")
        self.assertIsNone(menu())
        settle()
        popup = menu()
        self.assertIsNotNone(popup)
        self.assertIs(self.tk.focus_get(), t)
        self.assertIsNone(self.tk.grab_current())
        self.assertEqual(popup.items[0][1], "输入")
        t.event_generate("<Down>")
        self.tk.update()
        choice = popup.items[1][0]
        t.event_generate("<Tab>")
        self.tk.update()
        self.assertEqual(t.get("1.0","end-1c"), "in_txn."+choice)
        self.assertIsNone(menu())

        enter("exp_txn.")
        settle()
        popup = menu()
        self.assertIsNotNone(popup)
        for key in "check":
            t.event_generate("<KeyPress-"+key+">")
            self.tk.update()
        settle()
        self.assertIs(menu(), popup)
        self.assertEqual(popup.items, [("check_dout", "检查标志")])
        self.assertEqual(t.get("1.0", "end-1c"), "exp_txn.check")
        t.event_generate("<Return>")
        settle()
        self.assertIsNone(menu())
        self.assertEqual(t.get("1.0","end-1c"), "exp_txn.check_dout")
        enter("    in_txn.")
        settle()
        t.event_generate("<Down>")
        self.tk.update()
        choice = menu().items[1][0]
        t.event_generate("<Return>")
        self.tk.update()
        self.assertEqual(t.get("1.0","end-1c"), "    in_txn."+choice)
        self.assertIsNone(menu())
        t.event_generate("<Return>")
        self.assertEqual(t.get("1.0","end-1c"), "    in_txn."+choice+"\n    ")
        t.event_generate("<Tab>")
        self.assertTrue(t.get("1.0","end-1c").endswith("\t"))

        # Replace only the identifier under the cursor, in a single undo step.
        enter("in_txn.di_old;")
        t.mark_set("insert", "1.9")
        t.event_generate("<Tab>")
        self.tk.update()
        self.assertEqual(t.get("1.0", "end-1c"), "in_txn.din;")
        self.assertEqual(t.get("insert"), ";")
        t.edit_undo()
        self.tk.update()
        self.assertEqual(t.get("1.0", "end-1c"), "in_txn.di_old;")

        enter("in_txn.dix")
        t.event_generate("<BackSpace>")
        settle()
        self.assertEqual(menu().items, [("din", "输入")])
        t.event_generate("<Escape>")
        self.tk.update()
        self.assertIsNone(menu())
        self.assertEqual(t.get("1.0", "end-1c"), "in_txn.di")

        enter("exp_txn.")
        settle()
        self.assertIsNotNone(menu())
        next(w for w in walk(win) if isinstance(w, ttk.Entry)).focus_force()
        settle()
        self.assertIsNone(menu())
        t.focus_force()
        self.tk.update()

        for value in ("// in_txn.", "/* note\n in_txn.", '"exp_txn.', "other.di", "in_txn.unknown"):
            enter(value)
            settle()
            self.assertIsNone(menu(), value)
        for key in ("<Escape>", "<Left>"):
            enter("in_txn.")
            t.event_generate(key)
            settle()
            self.assertIsNone(menu())
        enter("in_txn.")
        a.popups.close_all()
        settle()
        self.assertFalse(self.errors, self.errors)

    def test_action_menu(self):
        from gui.widgets import ActionMenu
        from gui.desk import theme
        a = self.win
        a.tabs.select(1)
        self.tk.focus_force()
        self.tk.update()
        tree = a.t_instr.tree
        palettes = []
        for dark in (True, False):
            theme(a, dark)
            tree.event_generate("<Button-3>", x=10, y=12)
            self.tk.update()
            menu = next(w for w in tree.winfo_children() if isinstance(w, ActionMenu))
            palettes.append(menu.bg)
            menu.event_generate("<Escape>")
            self.tk.update()
            self.assertFalse(menu.winfo_exists())
        self.assertNotEqual(*palettes)
        self.assertFalse(self.errors, self.errors)

    def test_log_jump(self):
        import tkinter as tk
        a = self.win
        d = a.issues
        d.feed("\n$ make sim\n")
        d.feed("WARNING: test.sv:2\n[SCB MISMATCH][ch=A] RM txn_id=5\n")
        line = "[DIFF] dout | EXP: 0x11 | ACT: 0x21\n"
        d.feed(line+"middle\n"+line)
        d.feed("[make sim 结束, 返回码 1]\n")
        d.only.set(True)
        d.display()
        self.assertEqual(len(d.tree["columns"]),5)
        d.tree.focus(d.tree.get_children()[-1])
        a.outputs.select_view("操作")
        self.tk.update()
        d.jump()
        self.tk.update()
        t = a.outputs.run_text
        self.assertEqual(t.index("issue.first"),"7.0")
        self.assertEqual(t.get("issue.first","issue.last"),line.strip())
        self.assertTrue(t.winfo_ismapped())
        path = self.out/"sample.log"
        path.write_text("some text\n"+line+line)
        d.load_log(path)
        original_box = d.log_box
        d.tree.focus(d.tree.get_children()[-1])
        d.jump()
        self.tk.update()
        latest = [w for w in self.tk.winfo_children() if isinstance(w,tk.Toplevel)][-1]
        text = next(w for w in latest.winfo_children() if isinstance(w,tk.Text))
        self.assertIs(text, original_box)
        self.assertEqual(text.index("issue.first"),"3.0")
        latest.destroy()
        d.jump()
        self.tk.update()
        self.assertEqual(d.log_box.index("issue.first"), "3.0")
        self.assertFalse(self.errors, self.errors)

    def test_layout(self):
        from gui.desk import theme
        win = self.win
        out = win.outputs
        for width, height in [(1200, 800), (900, 570), (1400, 950)]:
            self.tk.geometry(f"{width}x{height}")
            for mode in ("操作", "终端", "双栏", "双栏"):
                out.select_view(mode)
                self.tk.update()
                if mode == "双栏":
                    self.assertAlmostEqual(out.log_panel.winfo_width()/out.winfo_width(), .4, delta=.02)
            for i, table in enumerate(win.tables):
                win.tabs.select(i+1)
                self.tk.update()
                self.assertGreater(table.master.winfo_height(), win.pages[i].winfo_height())
        for i, table in enumerate(win.tables):
            win.tabs.select(i+1)
            self.tk.update()
            row = table.trigger_add()
            self.tk.update()
            self.assertTrue(table.tree.bbox(row.id))
            self.assertTrue(table.tree.tag_has("new", row.id))
            self.assertEqual(table.tree.selection(), (row.id,))
            if table is win.t_instr:
                table.editor.insert(0, "NEW")
                self.assertEqual(row.vars["name"].get(), "NEW")
            table.finish()
            if table is win.t_instr:
                self.assertEqual(row.vars["name"].get(), "NEW")
                row.vars["name"].set("UPDATED")
                self.assertEqual(table.tree.set(row.id, "name"), "UPDATED")
        for dark in (True, False):
            theme(win, dark)
            self.assertNotEqual(win.t_stim.tree.tag_configure("new", "background"),
                                win.t_stim.tree.tag_configure("odd", "background"))
        self.assertFalse(self.errors, self.errors)

    def test_preserve_unrelated_edits(self):
        a = self.win
        a.t_stim.add_row(dict(sig="din",typ="fixed",val="5"))
        a.check()
        a.edit_custom(a.t_case.rows[0])
        self.tk.update()
        self.parent.write_text(PARENT.replace("'hA", "'hC"))
        a.live.request()
        self.assertTrue(a.live.busy())
        a.popups.close_all()
        self.wait_until(lambda: a.t_case.rows[0].extra["custom"][1]["val"] == "'hC")
        self.assertEqual(a.t_stim.rows[0].vars["val"].get(), "5")
        a.undo()
        self.assertFalse(a.t_stim.rows)
        self.assertEqual(a.t_case.rows[0].extra["custom"][1]["val"], "'hC")

    def test_watch_and_conflict(self):
        a = self.win
        a.live.interval = 80
        self.parent.write_text(PARENT.replace("'hA", "'hB"))
        self.wait_until(lambda: a.t_case.rows[0].extra["custom"][1]["val"] == "'hB")
        self.assertEqual(a.snapshot(), a.saved)
        a.t_case.rows[0].vars["name"].set("local")
        self.children.unlink()
        self.wait_until(lambda: a.live.blocked)
        self.assertEqual(a.t_case.rows[0].vars["name"].get(), "local")
        self.assertTrue(a.save_config())
        self.assertTrue(a.gui["draft"])
        with patch("tkinter.messagebox.askyesno", return_value=False) as cancel:
            a.live.request()
            self.wait_until(lambda: a.live.blocked)
            cancel.assert_called_once()
            self.assertEqual(a.t_case.rows[0].vars["name"].get(), "local")
        with patch("tkinter.messagebox.askyesno", return_value=True) as confirm:
            a.live.request()
            self.wait_until(lambda: not a.t_case.rows)
            confirm.assert_called_once()
        self.assertEqual(a.snapshot(), a.saved)
        self.assertNotIn("tc_one", a.cb_run["values"])
