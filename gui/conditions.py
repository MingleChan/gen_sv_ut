"""Build SV conditions from ports or instruction heads, keeping their scopes separate."""
import re
import tkinter as tk
from tkinter import ttk, messagebox

from .signals import SignalList, ask_value, literal


def compare(name, width, value):
    return f"{name} {'===' if width == 1 else '=='} {value}"


def sampling_expr(expr, inputs):
    """Only transfer expressions made of known pins, SV numbers and operators."""
    def member(match):
        name = match[1]
        if name == "beat_valid" or name not in inputs:
            raise ValueError(f"beat.{name} 依赖事务上下文，不能作为采样条件")
        return name

    expr = re.sub(r"\bbeat\s*\.\s*([a-zA-Z_]\w*)", member, expr.strip())
    remaining = re.sub(r"(?:\d[\d_]*)?'[sS]?[bBoOdDhH]\s*[0-9a-fA-FxXzZ?_]+|'[01xXzZ]", " ", expr)
    for token in re.findall(r"[a-zA-Z_][\w$]*", remaining):
        if token not in inputs and token != "inside":
            raise ValueError(f"无法在采样接口确认 {token}，请手动填写")
    if re.search(r'[."$;#@\\]|//|/\*|::|\x60', remaining):
        raise ValueError("含宏、注释或层次引用，请手动填写采样条件")
    return expr


def combine(parts, op="||", old="", mode=""):
    parts = list(dict.fromkeys(p.strip() for p in parts if p.strip()))
    if not parts:
        raise ValueError("没有可合并的非空条件")
    group = parts[0] if len(parts) == 1 else f" {op} ".join(f"({p})" for p in parts)
    return f"({old.strip()}) {mode} ({group})" if mode and old.strip() and group != old.strip() else group


class ConditionEditor(ttk.Frame):
    """One in-page editor, re-bound to the current row or input handshake."""
    def __init__(self, app):
        super().__init__(app.pages[0].inner)
        self.app = app
        self.row = None
        self.previous_height = None
        self.text = tk.StringVar(self)
        self.text.trace_add("write", self.changed)
        self.loading = False
        top = ttk.Frame(self)
        top.pack(fill="x")
        self.title = ttk.Label(top, style="CardTitle.TLabel")
        self.title.pack(side="left", padx=4)
        ttk.Button(top, text="返回时序图", width=10, command=self.close).pack(side="right")
        self.entry = ttk.Entry(top, font="TkFixedFont", exportselection=False)
        self.entry.pack(fill="x", expand=True, padx=5)
        self.entry.bind("<Escape>", lambda _: self.close())
        bar = ttk.Frame(self)
        bar.pack(fill="x", pady=2)
        for op in ("&&", "||", "!", "(", ")", "==", "===", "!=", "!=="):
            token = op if op in ("!", "(", ")") else f" {op} "
            ttk.Button(bar, text=op, width=4, command=lambda s=token: self.insert(s)).pack(side="left")
        ttk.Button(bar, text="清空", width=5, command=lambda: self.entry.delete(0,"end")).pack(side="right")
        self.lists = {}
        app.t_instr.tree.bind("<<TreeviewSelect>>", self.selected, add="+")

    def selected(self, *_):
        if self.row is None:
            return
        rows = self.app.t_instr.selected()
        if len(rows) == 1 and rows[0] is not self.row:
            self.open(rows[0], focus=False)
        elif self.row.id not in self.app.t_instr.index:
            self.close()

    def open(self, row=None, focus=True):
        a = self.app
        pane = a.pages[0].master
        if self.previous_height is None and pane.winfo_ismapped():
            self.previous_height = a.pages[0].winfo_height()
            # Make room for signal rows while keeping the instruction table visible.
            if self.previous_height < 310:
                pane.sash_place(0, 0, max(180, pane.winfo_height()-316))
        a.timeline.pack_forget()
        self.pack(fill="x", pady=2)
        self.row = row
        self.loading = True
        if row:
            self.title.configure(text="指令 · " + (row.vars["name"].get() or "未命名"))
            self.text.set(row.vars["cond"].get())
        else:
            self.title.configure(text="输入采样")
        self.entry.configure(textvariable=self.text if row else a.in_cond)
        self.loading = False
        key = bool(row)
        if key not in self.lists:
            names = a.in_sigs if row else a.all_sigs
            order = sorted(names, key=lambda n: not re.search(r"vld|valid|opcode|enable|ready|cmd", n, re.I))
            self.lists[key] = SignalList(self, order,
                {"信号名 · 点击插入":180, "位宽":52, "= 1":55, "= 0":55, "全 1":58, "指定值":76},
                lambda n: (n, a.widths.get(n) or "?", "= 1", "= 0", "全 1", "指定值…"),
                self.click, height=5)
        for view in self.lists.values():
            view.pack_forget()
        self.lists[key].pack(fill="x")
        a.pages[0].canvas.yview_moveto(0)
        self.entry.selection_clear()
        self.entry.icursor("end")
        self.entry.xview_moveto(1)
        if focus:
            self.entry.focus_set()

    def close(self):
        self.row = None
        self.pack_forget()
        if self.previous_height is not None:
            pane = self.app.pages[0].master
            pane.sash_place(0, 0, pane.winfo_height()-self.previous_height-6)
            self.previous_height = None
        self.app.timeline.pack(fill="x", pady=6)
        self.app.t_instr.tree.focus_set()

    def changed(self, *_):
        if not self.loading and self.row and self.row.id in self.app.t_instr.index:
            self.row.vars["cond"].set(self.text.get())

    def insert(self, token):
        w = self.entry
        if w.selection_present():
            start = w.index("sel.first")
            w.delete(start, "sel.last")
            w.icursor(start)
        w.insert("insert", token)
        w.xview("insert")
        w.focus_set()

    def click(self, name, column):
        width = self.app.widths.get(name)
        if column.startswith("信号名"):
            return self.insert(name)
        if column == "位宽":
            return
        if column == "指定值":
            value = ask_value(self, name, width)
            if not value:
                return
        else:
            value = "'1" if column == "全 1" else literal(width, int(column[-1]))
        self.insert(compare(name, width, value))


def merge_instructions(app):
    rows = app.t_instr.selected()
    if not rows:
        return app.log("请先选择一条或多条指令")
    try:
        parts = [sampling_expr(r.vars["cond"].get(), app.input_set) for r in rows]
        combine(parts)
    except ValueError as ex:
        return messagebox.showwarning("合并条件", str(ex), parent=app.root)
    return SamplingDialog(app, parts=parts)


class SamplingDialog(tk.Toplevel):
    """Preview the group operator separately from the operator joining the old filter."""
    def __init__(self, app, *, parts=None, names=None):
        super().__init__(app.root)
        self.app = app
        self.old = app.in_cond.get().strip()
        self.parts = parts
        self.names = names
        self.op = tk.StringVar(self, "||")
        self.mode = tk.StringVar(self, "")
        self.title("设置输入采样条件")
        x = max(0, min(app.root.winfo_rootx()+80, self.winfo_screenwidth()-610))
        y = max(0, min(app.root.winfo_rooty()+70, self.winfo_screenheight()-640))
        self.geometry(f"+{x}+{y}")
        self.transient(app.root)
        self.grab_set()
        self.bind("<Escape>", lambda _: self.destroy())
        box = ttk.Frame(self, padding=12)
        box.pack(fill="both", expand=True)
        if names:
            self.values = {n:literal(app.widths.get(n), 1) for n in names}
            top = ttk.Frame(box)
            top.pack(fill="x")
            ttk.Label(top, text=f"已选 {len(names)} 个输入", style="CardTitle.TLabel").pack(side="left")
            for v in (1, 0):
                ttk.Button(top, text=f"全部置 {v}", command=lambda x=v:self.set_all(x)).pack(side="right")
            self.list = SignalList(box, names,
                {"输入信号":155, "位宽":55, "比较值":110, "高":45, "低":45, "指定值":70},
                lambda n:(n, app.widths.get(n) or "?", self.values[n], "1", "0", "指定值…"),
                self.choose, height=min(len(names), 7))
            self.list.pack(fill="x")
        else:
            ttk.Label(box, text=f"已选 {len(parts)} 条指令    跳过 {parts.count('')} 条空条件",
                      style="CardTitle.TLabel").pack(anchor="w")
        for label, var, choices in [
            ("组内条件", self.op, [("任一满足  ||", "||"), ("全部满足  &&", "&&")]),
            ("写入方式", self.mode, [("替换", ""), ("与原条件相或", "||"), ("与原条件相与", "&&")])]:
            if var is self.mode and not self.old:
                continue
            line = ttk.Frame(box)
            line.pack(fill="x", pady=5)
            ttk.Label(line, text=label).pack(side="left")
            for text, value in choices:
                ttk.Radiobutton(line, text=text, variable=var, value=value,
                                command=self.preview).pack(side="left", padx=7)
        if self.old:
            old = ttk.Entry(box, font="TkFixedFont")
            old.insert(0, self.old)
            old.configure(state="readonly")
            ttk.Label(box, text="原条件").pack(anchor="w")
            old.pack(fill="x")
        ttk.Label(box, text="合并预览 · 可直接编辑").pack(anchor="w", pady=4)
        self.result = tk.Text(box, width=64, height=4, font="TkFixedFont", wrap="word", undo=True)
        self.result.pack(fill="both", expand=True)
        self.preview()
        ttk.Button(box, text="应用", style="Primary.TButton", command=self.apply).pack(side="right", pady=6)
        ttk.Button(box, text="取消", command=self.destroy).pack(side="right", padx=6)

    def choose(self, name, col):
        width = self.app.widths.get(name)
        if col in ("高", "低"):
            value = literal(width, int(col=="高"))
        elif col in ("指定值", "比较值"):
            value = ask_value(self, name, width, self.values[name])
        else:
            return
        if value:
            self.values[name] = value
            self.list.refresh(name)
            self.preview()

    def set_all(self, value):
        for n in self.names:
            self.values[n] = literal(self.app.widths.get(n), value)
        self.list.render()
        self.preview()

    def preview(self):
        parts = self.parts or [compare(n, self.app.widths.get(n), v) for n,v in self.values.items()]
        self.result.delete("1.0", "end")
        self.result.insert("1.0", combine(parts, self.op.get(), self.old, self.mode.get()))

    def apply(self):
        value = " ".join(self.result.get("1.0", "end-1c").splitlines()).strip()
        if value:
            self.app.check()
            self.app.in_cond.set(value)
            self.app.check()
            self.app.log("已更新输入采样条件，可用 Ctrl+Z 撤销")
            self.destroy()
