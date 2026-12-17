"""Read-only generation preview, with optional Tk interaction tests."""

import os
from pathlib import Path
import tempfile
import unittest

from gui.diff_preview import DiffPreview, FileDiff, snapshot


class DiffTests(unittest.TestCase):
    def test_snapshot_distinguishes_new_deleted_and_empty(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name in ("edit", "delete", "clear", "same"):
                (root / name).write_text("old\n")
            files = snapshot(root, {"edit": "new\n", "delete": None, "clear": "",
                                    "empty": "", "new": "added\n", "same": "old\n"})
            self.assertEqual([(k, f.status, f.added, f.removed) for k, f in files.items()], [
                ("edit", "修改", 1, 1), ("delete", "删除", 0, 1), ("clear", "修改", 0, 1),
                ("empty", "新增", 0, 0), ("new", "新增", 1, 0)])
            self.assertFalse((root / "new").exists())
            self.assertEqual((root / "delete").read_text(), "old\n")
            (root / "edit").write_text("changed since preview\n")
            self.assertEqual(files["edit"].old, ["old\n"])

    def test_layout_and_inline_differences(self):
        diff = FileDiff("start\nlat = 1;\nend\n", "start\nlat = 3;\nbeats = 2;\nend\n")
        (left, right), targets = diff.layout(True, False)
        self.assertEqual(targets, [2])
        self.assertEqual([line.old for line in left], [1, 2, 0, 3])
        self.assertEqual([line.new for line in right], [1, 2, 3, 4])
        self.assertEqual(left[2].tag, "blank")
        self.assertEqual(left[1].spans, ((6, 7),))
        self.assertEqual(right[1].spans, ((6, 7),))
        (rows,), targets = diff.layout(False, False)
        self.assertEqual([line.tag for line in rows], ["", "-", "+", "+", ""])
        self.assertEqual((rows[-1].old, rows[-1].new), (3, 4))
        (rows,), _ = FileDiff("  // a comment\n", "  return 0;\n").layout(False, True)
        self.assertTrue(all(not row.spans for row in rows))

    def test_fold_context_at_both_edges_and_between_edits(self):
        old = "".join(f"row{i}\n" for i in range(10))
        for before, after in [(old, "first\n"+old+"last\n"), ("first\n"+old+"last\n", old)]:
            diff = FileDiff(before, after)
            (rows,), targets = diff.layout(False, False)
            self.assertEqual(targets, [1, 9])
            self.assertEqual([r.text for r in rows if not r.tag],
                             ["row0", "row1", "row2", "row7", "row8", "row9"])
            self.assertEqual(rows[4].tag, "gap")
            (rows,), targets = diff.layout(False, True)
            self.assertEqual(len(rows), 12)
            self.assertEqual(targets, [1, 12])

    def test_repeated_lines_and_final_newline(self):
        old = "same\n" * 400
        diff = FileDiff(old, "same\n" * 23 + "edit\n" + "same\n" * 376)
        self.assertEqual((diff.added, diff.removed), (1, 1))
        (rows,), targets = diff.layout(False, False)
        self.assertEqual(len(rows), 10)
        self.assertEqual(targets, [5])
        (rows,), _ = FileDiff("a", "a\n").layout(False, False)
        self.assertIn("末尾无换行", rows[0].text)
        self.assertEqual(rows[1].text, "a")


@unittest.skipUnless(os.environ.get("UT_TEST_TK"), "set UT_TEST_TK=1 on a desktop")
class PreviewWindow(unittest.TestCase):
    def test_review(self):
        import tkinter as tk
        from gui.theme import setup_fonts
        root = tk.Tk()
        self.addCleanup(root.destroy)
        setup_fonts(root)
        errors = []
        root.report_callback_exception = lambda _, exc, tb: errors.append(exc)
        DiffPreview(root, {}).destroy()
        old = "".join(f"    logic signal_{i};\n" for i in range(120))
        new = old.replace("signal_4;", "signal_new;").replace("signal_99;", "signal_next;")
        window = DiffPreview(root, {"tb/model.sv": FileDiff(old, new),
                                    "tb/new.sv": FileDiff(None, new),
                                    "tb/gone.sv": FileDiff(old, None),
                                    "tb/empty.sv": FileDiff(None, "")})
        window.geometry("1250x500")
        root.update()
        self.assertEqual(len(window.panes), 2)
        self.assertEqual(len(window.targets), 2)
        self.assertTrue(window.panes[0].text.tag_ranges("-strong"))
        self.assertTrue(window.panes[1].text.tag_ranges("+strong"))
        self.assertEqual(window.panes[0].text["state"], "disabled")
        window.full.set(True)
        window.render()
        root.update()
        left, right = window.panes
        right.text.focus_force()
        root.update()
        right.text.event_generate("<F7>")
        root.update()
        self.assertEqual(window.index, 1)
        self.assertGreater(left.text.yview()[0], .5)
        right.text.event_generate("<Shift-F7>")
        root.update()
        self.assertEqual(window.index, 0)
        right.text.yview_moveto(.4)
        root.update()
        for box in (left.text, left.gutter, right.gutter):
            self.assertEqual(box.index("@0,0"), right.text.index("@0,0"))
        window.geometry("890x500")
        root.update()
        self.assertEqual(len(window.panes), 1)
        window.geometry("1250x500")
        root.update()
        for key in ("tb/new.sv", "tb/gone.sv"):
            window.tree.selection_set(key)
            root.update()
            self.assertEqual(len(window.panes), 1)
            self.assertEqual(window.path["text"], key)
            self.assertTrue(window.buttons[0].instate(["disabled"]))
        window.modes[True].invoke()
        root.update()
        self.assertEqual(len(window.panes), 2)
        window.tree.selection_set("tb/empty.sv")
        root.update()
        self.assertFalse(window.panes)
        self.assertIn("空文件", window.counter["text"])
        self.assertFalse(errors, errors)
