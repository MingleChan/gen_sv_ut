# -*- coding: utf-8 -*-
"""Non-modal secondary popups (file editor, custom signals table, RM function editor)."""

import pathlib
import textwrap
import tkinter as tk
from tkinter import messagebox, ttk
from typing import Any, Callable, Dict, List, Optional

from . import patcher as P
from .syntax import LANG_LABELS, SyntaxHighlighter, detect_lang
from .theme import PAL, make_card, sym
from .widgets import GridTable, Row


class PopupManager:
    """Tracks non-modal secondary popups: re-focuses duplicates, auto-saves on close."""

    def __init__(self, root: tk.Tk):
        self.root = root
        self._popups: Dict[Any, Any] = {}

    def _reuse(self, key: Any) -> bool:
        ent = self._popups.get(key)
        if key is not None and ent is not None:
            ent[0].deiconify()
            ent[0].lift()
            ent[0].focus_set()
            return True
        return False

    def close_all(self):
        for _w, close in list(self._popups.values()):
            close()

    def destroy_keys(self, keys):
        for key in keys:
            ent = self._popups.pop(key, None)
            if ent is not None:
                ent[0].destroy()

    def open_text(self, title: str, initial: str, on_close: Callable[[str], None],
                  tip: str = "", key: Any = None, lang: str = ""):
        if self._reuse(key):
            return
        win = tk.Toplevel(self.root)
        win.title(title)
        win.geometry("880x620")
        win.configure(bg=PAL["bg"])

        top = ttk.Frame(win, style="Head.TFrame")
        top.pack(fill="x")
        ttk.Label(top, text=tip or f"{title}（关闭窗口或点击右侧按钮自动保存）",
                  style="Tip.TLabel").pack(side="left", fill="x", expand=True)
        btn_save = ttk.Button(top, text=sym("✓ ") + "保存并关闭", style="Primary.TButton")
        btn_save.pack(side="right", padx=8, pady=4)
        if lang in LANG_LABELS:
            ttk.Label(top, text=LANG_LABELS[lang], style="Badge.TLabel").pack(side="right", padx=(0, 4), pady=4)
        tk.Frame(win, bg=PAL["border"], height=1).pack(fill="x")

        fr = ttk.Frame(win, style="Card.TFrame")
        fr.pack(fill="both", expand=True, padx=8, pady=8)
        t = tk.Text(
            fr, wrap="none", font="TkFixedFont", undo=True, bg="#FFFFFF", fg=PAL["fg"],
            relief="solid", bd=1, highlightbackground=PAL["border"], highlightthickness=0,
            padx=8, pady=6, spacing1=1, spacing3=1, selectbackground="#BFDBFE",
        )
        vs = ttk.Scrollbar(fr, orient="vertical", command=t.yview)
        hs = ttk.Scrollbar(fr, orient="horizontal", command=t.xview)
        t.configure(yscrollcommand=vs.set, xscrollcommand=hs.set)
        vs.pack(side="right", fill="y")
        hs.pack(side="bottom", fill="x")
        t.pack(side="left", fill="both", expand=True)
        t.insert("1.0", initial)
        t.edit_reset()
        t.edit_modified(False)
        if lang:
            t._highlighter = SyntaxHighlighter(t, lang)

        def close():
            content = t.get("1.0", "end-1c")
            self._popups.pop(key, None)
            win.destroy()
            on_close(content)
        btn_save.configure(command=close)
        win.protocol("WM_DELETE_WINDOW", close)
        self._popups[key] = (win, close)
        t.focus_set()

    def edit_file(self, out_dir: pathlib.Path, rel: str, log_fn: Callable[[str], None]):
        key = ("file", rel)
        if self._reuse(key):
            return
        path = out_dir / rel
        if not path.is_file():
            messagebox.showerror("文件不存在", str(path), parent=self.root)
            log_fn(f"打开 {rel} 失败: 文件不存在")
            return
        try:
            text = path.read_text(encoding="utf-8").replace("\r\n", "\n")
        except (OSError, UnicodeDecodeError) as ex:
            messagebox.showerror("读取失败", str(ex), parent=self.root)
            return
        log_fn(f"打开 {rel}")

        def save(content: str):
            if content == text:
                log_fn(f"关闭 {rel} (无修改)")
                return
            try:
                with open(path, "w", encoding="utf-8", newline="\n") as f:
                    f.write(content)
                log_fn(f"保存 {rel}")
            except OSError as ex:
                messagebox.showerror("写入失败", str(ex), parent=self.root)
                log_fn(f"保存 {rel} 失败: {ex}")
        self.open_text(f"编辑 {rel}", text, save, key=key, lang=detect_lang(rel))

    def edit_custom(self, case_row: Row, in_sigs: List[str],
                    on_saved: Callable[[], None], log_fn: Callable[[str], None]):
        key = ("custom", id(case_row))
        if self._reuse(key):
            return
        name = case_row.vars["name"].get() or "(未命名)"
        win = tk.Toplevel(self.root)
        win.title(f"自定义信号 - {name}")
        win.geometry("580x340")
        win.configure(bg=PAL["bg"])

        top = ttk.Frame(win, style="Head.TFrame")
        top.pack(fill="x")
        ttk.Label(top, text="对应 customize_txn()，关闭窗口自动保存", style="Tip.TLabel").pack(side="left")
        btn_save = ttk.Button(top, text=sym("✓ ") + "保存并关闭", style="Primary.TButton")
        btn_save.pack(side="right", padx=8, pady=4)
        tk.Frame(win, bg=PAL["border"], height=1).pack(fill="x")

        card = make_card(win)
        card.pack(fill="x", anchor="n", padx=10, pady=10)
        tbl = GridTable(card, [
            {"key": "sig", "title": "信号名", "kind": "combo", "width": 22, "values": lambda: in_sigs,
             "tip": "dut_txn 的输入信号 (下拉选择)"},
            {"key": "val", "title": "值", "kind": "entry", "width": 28, "weight": 1,
             "tip": "SV 表达式/字面量，如 1'b1、'h5A、8'd10"},
        ], title="自定义信号列表", unique=lambda s: s.strip(), first_label="信号 ")
        tbl.pack(fill="x", anchor="n", padx=8, pady=8)
        tbl.set_data(case_row.extra["custom"])

        def close():
            data = [d for d in tbl.get_data() if d["sig"] or d["val"]]
            self._popups.pop(key, None)
            win.destroy()
            case_row.extra["custom"] = data
            on_saved()
            log_fn(f"用例 '{name}': 保存自定义信号 ({len(data)} 项)")
        btn_save.configure(command=close)
        win.protocol("WM_DELETE_WINDOW", close)
        self._popups[key] = (win, close)

    def edit_rm(self, case_row: Row, kind: str, instr: Optional[Dict[str, Any]],
                on_saved: Callable[[], None], log_fn: Callable[[str], None]):
        key = ("rm", id(case_row))
        if self._reuse(key):
            return
        rtype, n = P.infer_rm(instr)
        multi_out = bool(instr and len(instr["lat"]) > 1)
        default = textwrap.dedent(P.default_rm_code(rtype, kind or "-", multi_out))
        cur = textwrap.dedent(case_row.extra["rm_code"] or default)
        base = case_row.vars["name"].get().strip().lower() or "?"
        fn = P.rm_func_name(rtype, multi_out)
        tip = (
            f"指令 '{kind or '全部'}' {sym('→', '->')} dut_rm_{rtype}"
            + (f" #({n})" if n else "")
            + f"，编辑 {fn} 整个函数（关闭窗口自动保存）"
        )
        log_fn(f"打开用例 '{base}' 的 RM判定 ({fn})")

        def save(content: str):
            case_row.extra["rm_code"] = "" if textwrap.dedent(content).strip() == default.strip() else content
            on_saved()
            log_fn(f"用例 '{base}': 保存 RM判定 ({fn})")
        self.open_text(f"RM判定 - {base} / {kind or '全部'}", cur, save, tip, key=key, lang="sv")
