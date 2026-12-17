import contextlib
import os
import shutil
import tempfile
import time
import tkinter as tk
import unittest
from pathlib import Path
from tkinter import ttk
from unittest.mock import patch

from gui import config, launcher
import test_generator


class History(unittest.TestCase):
    def test_history_is_bounded_deduplicated_and_tolerates_damage(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp).resolve()
            history = base/"history.json"
            history.write_text("invalid", encoding="utf8")
            with patch.object(config, "recent_path", return_value=history):
                self.assertEqual(config.recent_projects(), [])
                projects = [base/str(i)/"同名工程" for i in range(10)]
                for path in projects:
                    config.remember_project(path)
                config.remember_project(projects[-3])
                recent = config.recent_projects()
                self.assertEqual(len(recent), 8)
                self.assertEqual(recent[:3], [projects[-3], projects[-1], projects[-2]])
                self.assertEqual(len(set(recent)), 8)
                history.unlink()
                history.mkdir()
                config.remember_project(projects[0])
                self.assertEqual(config.recent_projects(), [])

    def test_prepare_dut_does_not_overwrite(self):
        with tempfile.TemporaryDirectory() as tmp, contextlib.chdir(tmp):
            path = test_generator.ROOT/"examples/increment.sv"
            out, cfg, messages = launcher.prepare(path, generate=True)
            self.assertEqual(out, Path.cwd()/"ut_increment")
            self.assertEqual(cfg["dut"]["module"], "increment")
            self.assertIsInstance(messages, list)
            with self.assertRaises(FileExistsError):
                launcher.prepare(path, generate=True)


def walk(parent):
    for child in parent.winfo_children():
        yield child
        yield from walk(child)


@unittest.skipUnless(os.environ.get("UT_TEST_TK"), "requires Tk display")
class Launcher(unittest.TestCase):
    generate = test_generator.Project.generate

    def setUp(self):
        test_generator.Project.setUp(self)
        self.generate()
        self.other = self.root/"另一个 项目"
        shutil.copytree(self.out, self.other)
        self.enterContext(patch.object(config, "recent_path", return_value=self.root/"recent.json"))
        self.error = self.enterContext(patch("tkinter.messagebox.showerror"))
        self.win = tk.Tk()
        self.addCleanup(self.win.destroy)
        self.errors = []
        self.win.report_callback_exception = lambda _, exc, tb: self.errors.append(exc)
        self.win.withdraw()
        launcher.setup_fonts(self.win)
        launcher.show_picker(self.win)
        self.win.update()
        self.open_button = next(w for w in walk(self.win) if isinstance(w, ttk.Button)
                                and w["text"] == "打开已有 UT 工程")

    def tearDown(self):
        self.assertFalse(self.errors)

    def settle(self):
        deadline = time.monotonic()+6
        while self.win.project_loading and time.monotonic() < deadline and not self.errors:
            self.win.update()
            time.sleep(.01)
        self.win.update()
        self.assertFalse(self.win.project_loading, self.errors)
        self.assertIsNone(self.win.grab_current())

    def open_first(self):
        with patch.object(launcher.filedialog, "askdirectory", return_value=str(self.out)):
            self.open_button.invoke()
        self.assertEqual(self.win.state(), "withdrawn")
        loading = self.win.grab_current()
        self.assertTrue(any(isinstance(w, ttk.Progressbar) for w in walk(loading)))
        self.settle()
        self.assertFalse(loading.winfo_exists())
        self.assertFalse(self.open_button.winfo_exists())
        self.assertTrue(self.win.winfo_viewable())
        return self.win.current_app

    def test_picker_error_and_retry(self):
        with patch.object(launcher.filedialog, "askdirectory", return_value=str(self.root)):
            self.open_button.invoke()
        self.settle()
        self.error.assert_called_once()
        self.assertTrue(self.open_button.winfo_viewable())
        self.assertEqual(config.recent_projects(), [])
        self.open_first()
        self.assertEqual(config.recent_projects(), [self.out])

    def test_menu_new_cancel_and_same_project(self):
        app = self.open_first()
        button = next(w for w in walk(app.view) if isinstance(w, ttk.Menubutton) and w["text"] == "菜单")
        self.assertFalse(any(isinstance(w, ttk.Button) and w["text"] == "导航" for w in walk(app.view)))
        menu = button.nametowidget(button["menu"])
        config.remember_project(self.other)
        menu.post(10, 10)
        menu.unpost()
        recent = menu.nametowidget(menu.entrycget("最近项目", "menu"))
        self.assertIn(str(self.other), recent.entrycget(0, "label"))
        self.assertEqual(str(recent.entrycget(1, "state")), "disabled")
        with patch.object(launcher, "choose_window", side_effect=[None, "new"]) as choose, \
                patch.object(launcher.subprocess, "Popen") as spawn:
            launcher.switch_project(app, self.out)
            choose.assert_not_called()
            recent.invoke(0)
            spawn.assert_not_called()
            with patch.object(launcher.filedialog, "askdirectory", return_value=str(self.other)):
                menu.invoke("打开项目…")
            self.assertEqual(spawn.call_args.args[0][-3:], ["--gui", "-o", str(self.other)])
        self.assertIs(self.win.current_app, app)
        self.assertFalse(app.runner._stopped)

    def test_current_window_reuses_root_and_restores_draft(self):
        old = self.open_first()
        old.in_cond.set("in_valid")
        self.win.geometry("1070x630+40+50")
        self.win.update()
        geometry = self.win.geometry()

        def confirm():
            dialog = self.win.grab_current()
            try:
                next(w for w in walk(dialog) if isinstance(w, ttk.Button) and w["text"] == "在当前窗口打开").invoke()
            finally:
                if dialog.winfo_exists():
                    dialog.destroy()

        self.win.after(40, confirm)
        launcher.switch_project(old, self.other)
        self.settle()
        new = self.win.current_app
        self.assertIs(new.root, old.root)
        self.assertEqual(new.out_dir, self.other)
        self.assertEqual(self.win.geometry(), geometry)
        self.assertTrue(old.runner._stopped)
        self.assertFalse(old.view.winfo_exists())
        self.assertEqual(config.recent_projects(), [self.other, self.out])
        self.assertEqual(config.load(self.out)["gui"]["in_cond"], "in_valid")
        with patch.object(launcher, "choose_window", return_value="current"):
            launcher.switch_project(new, self.out)
        self.settle()
        self.assertEqual(self.win.current_app.in_cond.get(), "in_valid")
        self.assertEqual(self.win.bind("<Control-s>").count('== "break"'), 1)
        self.error.assert_not_called()

    def test_editor_stays_open_if_file_cannot_be_saved(self):
        app = self.open_first()
        rel = "rtl/rtl.f"
        app.popups.edit_file(app.out_dir, rel, app.log)
        editor, _ = app.popups._popups["file", rel]
        text = next(w for w in walk(editor) if isinstance(w, tk.Text))
        text.insert("end", "// keep this edit")
        with patch.object(launcher, "choose_window", return_value="current"), \
                patch("gui.popups.open", side_effect=PermissionError("read-only")):
            launcher.switch_project(app, self.other)
            self.settle()
        self.assertIs(self.win.current_app, app)
        self.assertTrue(editor.winfo_exists())
        self.assertIn("// keep this edit", text.get("1.0", "end"))

    def test_switch_preserves_work_on_read_and_save_errors(self):
        app = self.open_first()
        app.in_cond.set("in_valid")
        with patch.object(launcher, "choose_window", return_value="current"):
            cfg = config.config_path(self.other)
            cfg.write_text("{", encoding="utf8")
            launcher.switch_project(app, self.other)
            self.settle()
            self.error.assert_called_once()
            self.assertIs(self.win.current_app, app)
            cfg.unlink()
            with patch.object(config, "save", side_effect=OSError("read-only")):
                launcher.switch_project(app, self.other)
                self.settle()
            self.assertEqual(self.error.call_count, 2)
            self.assertIs(self.win.current_app, app)
            self.assertEqual(app.in_cond.get(), "in_valid")
            self.assertTrue(app.view.winfo_viewable())
            self.assertFalse(app.runner._stopped)
            self.assertEqual(config.recent_projects(), [self.out])
