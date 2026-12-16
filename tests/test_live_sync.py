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
            table.finish()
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
