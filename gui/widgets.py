# -*- coding: utf-8 -*-
"""Reusable tkinter/ttk widgets: ToolTip, GridTable, port/param list box, and split output panels."""

import copy
import time
import tkinter as tk
from tkinter import messagebox, ttk
from typing import Any, Callable, Dict, List, Optional

from .theme import PAL, get_font, make_card, sym


class ToolTip:
    def __init__(self, widget, text: str):
        self.widget, self.text, self.tw = widget, text, None
        widget.bind("<Enter>", self.show, add="+")
        widget.bind("<Leave>", self.hide, add="+")

    def show(self, _e=None):
        if self.tw:
            return
        x = self.widget.winfo_rootx() + 12
        y = self.widget.winfo_rooty() + self.widget.winfo_height() + 4
        self.tw = tw = tk.Toplevel(self.widget)
        tw.wm_overrideredirect(True)
        tw.wm_geometry(f"+{x}+{y}")
        tk.Label(
            tw, text=self.text, justify="left", background="#1E293B", foreground="#F8FAFC",
            relief="solid", borderwidth=1, highlightbackground="#334155",
            wraplength=360, padx=8, pady=4,
        ).pack()

    def hide(self, _e=None):
        if self.tw:
            self.tw.destroy()
            self.tw = None


class Row:
    def __init__(self):
        self.vars: Dict[str, tk.StringVar] = {}
        self.widgets: Dict[str, Any] = {}
        self.extra: Dict[str, Any] = {}
        self.del_btn = None


class GridTable(ttk.Frame):
    """Table with '+' button (optionally inline with title); header visible only while rows exist."""

    def __init__(
        self, master, columns: List[Dict[str, Any]], extras: Optional[Dict[str, Any]] = None,
        on_change: Optional[Callable] = None, on_add: Optional[Callable] = None,
        on_remove: Optional[Callable] = None, confirm_remove: Optional[Callable] = None,
        on_layout: Optional[Callable] = None, unique: Optional[Callable[[str], str]] = None,
        first_label: str = "", title: str = "", hint: str = "",
    ):
        super().__init__(master, style="Card.TFrame")
        self.unique, self.first_label, self._warning = unique, first_label, False
        self.on_layout = on_layout
        self.columns, self.extras = columns, extras or {}
        self.on_change, self.on_add, self.on_remove, self.confirm_remove = (
            on_change, on_add, on_remove, confirm_remove,
        )
        self.rows: List[Row] = []
        self._head: List[Any] = []
        top = ttk.Frame(self, style="Card.TFrame")
        top.pack(fill="x")
        if title:
            ttk.Label(top, text=title, style="CardTitle.TLabel").pack(side="left", padx=(0, 8))
        self.add_btn = ttk.Button(top, text="+", width=2, style="Add.TButton", command=self._add_click)
        self.add_btn.pack(side="left")
        ToolTip(self.add_btn, "新增一行")
        if hint:
            ttk.Label(top, text=hint, style="CardMuted.TLabel").pack(side="right")
        self.body = ttk.Frame(self, style="Card.TFrame")
        self._body_shown = False
        for j, col in enumerate(columns):
            self.body.columnconfigure(j, weight=col.get("weight", 0))

    def _add_click(self):
        row = self.add_row()
        if self.on_add:
            self.on_add(row)

    def add_row(self, values: Optional[Dict[str, Any]] = None) -> Row:
        values = values or {}
        row = Row()
        for k, dv in self.extras.items():
            row.extra[k] = copy.deepcopy(values.get(k, dv))
        for col in self.columns:
            key, kind = col["key"], col["kind"]
            if kind == "button":
                w = ttk.Button(self.body, width=col.get("width", 14),
                               command=lambda r=row, c=col: c["command"](r))
            else:
                var = tk.StringVar(value=str(values.get(key, "")))
                var.trace_add("write", lambda *a, r=row, k=key: self._changed(r, k))
                row.vars[key] = var
                if kind == "entry":
                    w = ttk.Entry(self.body, textvariable=var, width=col.get("width", 12), font="TkFixedFont")
                else:
                    w = ttk.Combobox(
                        self.body, textvariable=var, state="readonly", width=col.get("width", 12),
                        font="TkFixedFont", postcommand=lambda r=row, c=col: self._fill(r, c),
                    )
                    row.widgets[key] = w
                    self._fill(row, col)
            row.widgets[key] = w
            if self.unique and key == self.columns[0]["key"]:
                if kind == "entry":
                    w.bind("<FocusOut>", lambda e, r=row: self._check_unique(r), add="+")
                    w.bind("<Return>", lambda e, r=row: self._check_unique(r), add="+")
                elif kind == "combo":
                    w.bind("<<ComboboxSelected>>", lambda e, r=row: self._check_unique(r), add="+")
        row.del_btn = ttk.Button(self.body, text="-", width=2, style="Del.TButton",
                                 command=lambda r=row: self.remove_row(r))
        ToolTip(row.del_btn, "删除该行")
        self.rows.append(row)
        self._relayout()
        if self.on_layout:
            self.after_idle(self.on_layout)
        for col in self.columns:
            if self.on_change and col["kind"] != "button":
                self.on_change(row, col["key"])
        self.refresh()
        return row

    def _check_unique(self, row: Row):
        """Forbid duplicate values in the first column: clear the offending cell and warn."""
        if self._warning or row not in self.rows:
            return
        var = row.vars[self.columns[0]["key"]]
        val = self.unique(var.get())
        if not val:
            return
        for o in self.rows:
            if o is not row and self.unique(o.vars[self.columns[0]["key"]].get()) == val:
                shown = var.get()
                self._warning = True
                try:
                    var.set("")
                    messagebox.showwarning(
                        "重复", f"{self.first_label}'{shown}'已存在, 同一个表中不允许重复",
                        parent=self.winfo_toplevel(),
                    )
                finally:
                    self._warning = False
                return

    def _fill(self, row: Row, col: Dict[str, Any]):
        row.widgets[col["key"]].configure(values=list(col["values"]()))

    def _changed(self, row: Row, key: str):
        if self.on_change:
            self.on_change(row, key)
        self.refresh()

    def remove_row(self, row: Row, ask: bool = True):
        if ask and self.confirm_remove and not self.confirm_remove(row):
            return
        for w in row.widgets.values():
            w.destroy()
        row.del_btn.destroy()
        self.rows.remove(row)
        self._relayout()
        if self.on_layout:
            self.after_idle(self.on_layout)
        if self.on_remove:
            self.on_remove(row)
        self.refresh()

    def _relayout(self):
        for w in self._head:
            w.destroy()
        self._head = []
        # A gridded frame keeps its old size after its last child is destroyed -> hide when empty.
        if self.rows and not self._body_shown:
            self.body.pack(fill="x", expand=False, pady=(6, 0))
            self._body_shown = True
        elif not self.rows and self._body_shown:
            self.body.pack_forget()
            self._body_shown = False
        if not self.rows:
            return
        for j, col in enumerate(self.columns):
            a = ttk.Label(self.body, text=col["title"], style="ColHead.TLabel")
            ToolTip(a, col["tip"])
            a.grid(row=0, column=j, padx=3, pady=(0, 2), sticky="w")
            self._head.append(a)
        for i, row in enumerate(self.rows):
            for j, col in enumerate(self.columns):
                row.widgets[col["key"]].grid(row=i + 1, column=j, padx=3, pady=2, sticky="ew")
            row.del_btn.grid(row=i + 1, column=len(self.columns), padx=(4, 0), pady=2)

    def refresh(self):
        for row in self.rows:
            for col in self.columns:
                if col["kind"] == "button":
                    w = row.widgets[col["key"]]
                    w.configure(text=col["text"](row))
                    if "style_fn" in col:
                        w.configure(style=col["style_fn"](row))
                    en = col.get("enabled", lambda r: True)(row)
                    w.state(["!disabled"] if en else ["disabled"])

    def get_data(self) -> List[Dict[str, Any]]:
        out = []
        for row in self.rows:
            d = {k: v.get() for k, v in row.vars.items()}
            d.update(copy.deepcopy(row.extra))
            out.append(d)
        return out

    def set_data(self, data: List[Dict[str, Any]]):
        for row in list(self.rows):
            self.remove_row(row, ask=False)
        for d in data:
            self.add_row(d)


def make_copy_text(parent, title: str, lines, badge_bg: str, badge_fg: str, right_fg: str) -> tk.Frame:
    """Styled read-only selectable/copyable port/param list with zebra striping & right-aligned 2nd col."""
    box = make_card(parent, bg=PAL["card"])
    hdr = ttk.Frame(box, style="Head.TFrame")
    hdr.pack(fill="x")
    ttk.Label(hdr, text=title, style="HeadTitle.TLabel").pack(side="left", padx=7, pady=3)
    badge_txt = sym(f"{len(lines)} · 可滚动", f"{len(lines)} (可滚动)") if len(lines) > 10 else str(len(lines))
    tk.Label(hdr, text=badge_txt, bg=badge_bg, fg=badge_fg, padx=6, pady=0,
             font=get_font(hdr, "badge")).pack(side="right", padx=6, pady=3)
    tk.Frame(box, bg="#E2E8F0", height=1).pack(fill="x")

    inner = ttk.Frame(box, style="Card.TFrame")
    inner.pack(fill="both", expand=True)
    txt = tk.Text(
        inner, height=min(max(len(lines), 1), 10), width=32, wrap="none", font="TkFixedFont",
        bg="#FFFFFF", fg=PAL["fg"], relief="flat", bd=0, highlightthickness=0,
        padx=6, pady=3, spacing1=1, spacing3=1, selectbackground="#BFDBFE", selectforeground="#1E3A5F",
    )
    txt.tag_configure("zebra", background=PAL["zebra"])
    txt.tag_configure("meta", foreground=right_fg)
    for idx, (a, b) in enumerate(lines):
        if idx > 0:
            txt.insert("end", "\n")
        txt.insert("end", a)
        if b:
            txt.insert("end", "\t")
            txt.insert("end", b, ("meta",))
    for idx in range(1, len(lines), 2):
        txt.tag_add("zebra", f"{idx + 1}.0", f"{idx + 1}.0 + 1 line")
    txt.tag_raise("sel")

    hsb = ttk.Scrollbar(inner, orient="horizontal", command=txt.xview)
    txt.configure(xscrollcommand=hsb.set)
    if len(lines) > 10:
        vsb = ttk.Scrollbar(inner, orient="vertical", command=txt.yview)
        txt.configure(yscrollcommand=vsb.set)
        vsb.grid(row=0, column=1, sticky="ns")

        def wheel(e):
            n = -1 if (getattr(e, "num", 0) == 4 or getattr(e, "delta", 0) > 0) else 1
            txt.yview_scroll(n, "units")
            return "break"
        for ev in ("<MouseWheel>", "<Button-4>", "<Button-5>"):
            txt.bind(ev, wheel)
    txt.grid(row=0, column=0, sticky="nsew")
    hsb.grid(row=1, column=0, sticky="ew")
    inner.columnconfigure(0, weight=1)
    inner.rowconfigure(0, weight=1)

    def on_key(e):
        if (e.state & 0x4) and e.keysym.lower() in ("c", "insert"):
            return None
        return "break"
    txt.bind("<Key>", on_key)
    txt.bind("<Control-a>", lambda e: (txt.tag_add("sel", "1.0", "end"), "break")[1])

    def copy_sel():
        try:
            s = txt.get("sel.first", "sel.last")
        except tk.TclError:
            s = txt.get("1.0", "end-1c")
        txt.clipboard_clear()
        txt.clipboard_append(s)
    menu = tk.Menu(txt, tearoff=0)
    menu.add_command(label="复制选中 (无选中则复制全部)", command=copy_sel)
    txt.bind("<Button-3>", lambda e: menu.tk_popup(e.x_root, e.y_root))

    def set_tab(_e=None):
        w = txt.winfo_width() - 2 * (
            int(txt.cget("borderwidth")) + int(txt.cget("highlightthickness")) + int(txt.cget("padx"))
        ) - 2
        if w > 20:
            txt.configure(tabs=(w, "right"))
    txt.bind("<Configure>", set_tab)
    return box


class OutputPanels(ttk.PanedWindow):
    """Draggable 35% light operation log + 65% dark compile/run terminal."""

    def __init__(self, master):
        super().__init__(master, orient="horizontal")
        self._sash_inited = False
        self.auto_scroll = tk.BooleanVar(value=True)
        p_log, self.log_text = self._make_log_panel()
        p_run, self.run_text = self._make_term_panel()
        self.add(p_log, weight=35)
        self.add(p_run, weight=65)
        self.bind("<Configure>", self._init_sash)

    def _init_sash(self, e):
        if not self._sash_inited and e.width > 100:
            self._sash_inited = True
            self.after_idle(lambda w=e.width: self.sashpos(0, int(w * 0.35)))

    @staticmethod
    def clear_text(t: tk.Text):
        t.configure(state="normal")
        t.delete("1.0", "end")
        t.configure(state="disabled")

    def _make_log_panel(self):
        box = make_card(self, bg=PAL["card"])
        hdr = ttk.Frame(box, style="Head.TFrame")
        hdr.pack(fill="x")
        ttk.Label(hdr, text="操作日志", style="HeadTitle.TLabel").pack(side="left", padx=8, pady=3)
        ttk.Button(hdr, text="清空", style="Link.TButton",
                   command=lambda: self.clear_text(self.log_text)).pack(side="right", padx=6, pady=2)
        tk.Frame(box, bg="#E2E8F0", height=1).pack(fill="x")

        inner = ttk.Frame(box, style="Card.TFrame")
        inner.pack(fill="both", expand=True)
        inner.columnconfigure(0, weight=1)
        inner.rowconfigure(0, weight=1)
        t = tk.Text(
            inner, height=11, width=10, wrap="char", font="TkFixedFont", state="disabled",
            bg="#FFFFFF", fg=PAL["fg"], relief="flat", bd=0, highlightthickness=0,
            padx=7, pady=5, spacing1=1, spacing3=1, selectbackground="#BFDBFE",
        )
        t.tag_configure("ts", foreground="#94A3B8")
        t.tag_configure("ok", foreground="#15803D")
        t.tag_configure("err", foreground="#DC2626")
        t.tag_configure("cmd", foreground="#1D4ED8")
        t.tag_configure("warn", foreground="#B45309")
        t.tag_raise("sel")
        sb = ttk.Scrollbar(inner, orient="vertical", command=t.yview)
        t.configure(yscrollcommand=sb.set)
        t.grid(row=0, column=0, sticky="nsew")
        sb.grid(row=0, column=1, sticky="ns")
        return box, t

    def _make_term_panel(self):
        box = make_card(self, bg=PAL["term_bg"])
        hdr = ttk.Frame(box, style="Head.TFrame")
        hdr.pack(fill="x")
        ttk.Label(hdr, text="编译运行输出", style="HeadTitle.TLabel").pack(side="left", padx=8, pady=3)
        ttk.Button(hdr, text="清空", style="Link.TButton",
                   command=lambda: self.clear_text(self.run_text)).pack(side="right", padx=6, pady=2)
        ttk.Checkbutton(hdr, text="自动滚底", variable=self.auto_scroll,
                        style="Head.TCheckbutton").pack(side="right", padx=(0, 4), pady=2)
        tk.Frame(box, bg="#2E3748", height=1).pack(fill="x")

        inner = tk.Frame(box, bg=PAL["term_bg"], bd=0)
        inner.pack(fill="both", expand=True)
        inner.columnconfigure(0, weight=1)
        inner.rowconfigure(0, weight=1)
        t = tk.Text(
            inner, height=11, width=10, wrap="char", font="TkFixedFont", state="disabled",
            bg=PAL["term_bg"], fg=PAL["term_fg"], insertbackground="#F8FAFC",
            relief="flat", bd=0, highlightthickness=0, padx=8, pady=6, spacing1=1, spacing3=1,
            selectbackground="#334155", selectforeground="#F8FAFC",
        )
        t.tag_configure("cmd", foreground="#60A5FA")
        t.tag_configure("pass", foreground="#34D399")
        t.tag_configure("err", foreground="#F87171")
        t.tag_configure("warn", foreground="#FBBF24")
        t.tag_raise("sel")
        sb = ttk.Scrollbar(inner, orient="vertical", command=t.yview)
        t.configure(yscrollcommand=sb.set)
        t.grid(row=0, column=0, sticky="nsew")
        sb.grid(row=0, column=1, sticky="ns")
        return box, t

    def log(self, msg: str):
        t = self.log_text
        t.configure(state="normal")
        t.insert("end", f"[{time.strftime('%H:%M:%S')}] ", ("ts",))
        tag = None
        if any(k in msg for k in ("失败", "错误")) or ("返回码" in msg and not msg.endswith("返回码 0")):
            tag = "err"
        elif any(k in msg for k in ("完成", "返回码 0")):
            tag = "ok"
        elif msg.startswith("执行:"):
            tag = "cmd"
        elif "删除" in msg:
            tag = "warn"
        t.insert("end", msg + "\n", (tag,) if tag else ())
        t.see("end")
        t.configure(state="disabled")

    def append_term(self, s: str):
        t = self.run_text
        t.configure(state="normal")
        for line in s.splitlines(keepends=True):
            low = line.lower()
            tag = None
            if line.startswith("$ "):
                tag = "cmd"
            elif any(k in low for k in ("[error]", "[fail]", "error:", "fatal", "test_fail")) or (
                "返回码" in line and "返回码 0]" not in line
            ):
                tag = "err"
            elif any(k in low for k in ("simulation pass", "返回码 0]", "[pass]")):
                tag = "pass"
            elif "[warn]" in low or "warning:" in low:
                tag = "warn"
            t.insert("end", line, (tag,) if tag else ())
        if self.auto_scroll.get():
            t.see("end")
        t.configure(state="disabled")
