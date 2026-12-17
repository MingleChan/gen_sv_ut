"""Searchable, bounded Treeviews used by conditions and per-case overrides."""
import re
import tkinter as tk
from tkinter import ttk, messagebox

from .dialogs import dialog_body, place_dialog
from .theme import PAL
from .widgets import ActionMenu
from .table_controls import CellControls


def literal(width, number):
    if not width:
        return str(number)
    if number < 0 or number.bit_length() > width:
        raise ValueError(f"{number} 超出 {width} 位无符号范围")
    return f"{width}'{'b' if width == 1 else 'd'}{number}"


def ask_value(owner, name, width, initial=""):
    parent = owner.winfo_toplevel()
    previous = parent.grab_current()
    win = tk.Toplevel(parent)
    result = None

    def accept(*_):
        nonlocal result
        value = entry.get().strip()
        if not value:
            return
        try:
            result = literal(width, int(value)) if re.fullmatch("[0-9]+", value) else value
        except ValueError as ex:
            return messagebox.showwarning("数值越界", str(ex), parent=win)
        win.destroy()

    box = dialog_body(win, "指定值", f"{name}   /   {width or '?'} bit", accept)
    ttk.Label(box, text="十进制数或 SV 表达式", style="CardTitle.TLabel").pack(anchor="w")
    entry = ttk.Entry(box, font="TkFixedFont", width=46)
    entry.pack(fill="x", pady=(6,0))
    entry.insert(0, initial)
    entry.selection_range(0, "end")
    entry.bind("<Return>", accept)
    place_dialog(win, parent, modal=True)
    entry.focus_set()
    win.wait_window()
    if previous and previous.winfo_exists():
        previous.grab_set()
    return result


def patterns(width):
    yield "全 1", "'1"
    if width and width > 1:
        for pair in ("10", "01"):
            yield f"交替 {pair}", f"{width}'b" + (pair*width)[:width]


def popup(owner, title, items):
    ActionMenu(owner, owner.winfo_pointerx(), owner.winfo_pointery(), title, items)


class SignalList(ttk.Frame):
    """Bound the number of Tcl items even for designs with many thousands of ports."""
    size = 100

    def __init__(self, parent, names, columns, describe, action, *, buttons, editable=(), configured=None, height=5):
        super().__init__(parent)
        self.names = list(names)
        self.search_names = [n.lower() for n in self.names]
        self.describe, self.action, self.configured = describe, action, configured
        self.page = 0
        self.columns = list(columns)
        self.editable = editable
        bar = ttk.Frame(self)
        bar.pack(fill="x", pady=3)
        self.query = tk.StringVar(self)
        ttk.Label(bar, text="搜索").pack(side="left")
        self.search = ttk.Entry(bar, width=17, textvariable=self.query)
        self.search.pack(side="left", padx=4)
        self.only = tk.BooleanVar(self)
        if configured is not None:
            ttk.Checkbutton(bar, text="仅已配置", variable=self.only, command=self.filter).pack(side="left")
        self.next = ttk.Button(bar, text="下一页", width=6, command=lambda: self.move(1))
        self.prev = ttk.Button(bar, text="上一页", width=6, command=lambda: self.move(-1))
        for button in (self.next, self.prev):
            button.pack(side="right")
        self.count = ttk.Label(bar, width=1, anchor="e")
        self.count.pack(side="right", fill="x", expand=True, padx=6)
        tree = self.tree = ttk.Treeview(self, show="headings", columns=self.columns, height=height)
        for key, width in columns.items():
            tree.heading(key, text=key, anchor="w")
            tree.column(key, width=width, minwidth=min(width, 75), stretch=width >= 100)
        tree.tag_configure("configured", foreground="#93C5FD" if PAL["card"]=="#222A38" else PAL["primary"])
        tree.tag_configure("odd", background=PAL["zebra"])
        x = ttk.Scrollbar(self, orient="horizontal", command=tree.xview)
        y = ttk.Scrollbar(self, command=tree.yview)
        x.pack(side="bottom", fill="x")
        y.pack(side="right", fill="y")
        tree.pack(fill="both", expand=True)
        tree.bind("<ButtonRelease-1>", self.click)
        tree.bind("<Double-1>", lambda e: self.click(e, editing=True))
        self.controls = CellControls(tree, x, y, {key:"menu" if key=="更多" else "button"
                                                for key in buttons}, action)
        self.query.trace_add("write", self.filter)
        self.filter()

    def filter(self, *_):
        words = self.query.get().lower().split()
        only = self.only.get()
        self.matches = [n for n, key in zip(self.names, self.search_names)
                        if (not only or n in self.configured) and all(w in key for w in words)]
        if self.configured is not None:
            self.matches.sort(key=lambda n: n not in self.configured)
        self.page = 0
        self.render()

    def move(self, delta):
        self.page += delta
        self.render()

    def render(self):
        self.page = max(0, min(self.page, (len(self.matches)-1)//self.size))
        self.tree.delete(*self.tree.get_children())
        start = self.page*self.size
        for i, name in enumerate(self.matches[start:start+self.size]):
            self.tree.insert("", "end", iid=name)
            self.refresh(name, i)
        self.tree.yview_moveto(0)
        self.controls.request()
        self.prev.state(["disabled" if not start else "!disabled"])
        self.next.state(["disabled" if start+self.size >= len(self.matches) else "!disabled"])
        self.update_count()

    def update_count(self):
        total = len(self.matches)
        start = self.page*self.size
        prefix = f"已配置 {len(self.configured)}    " if self.configured is not None else ""
        self.count.configure(text=f"{prefix}{start+1 if total else 0}–{min(total, start+self.size)} / {total}")

    def refresh(self, name, index=None):
        if not self.tree.exists(name):
            return
        if index is None:
            index = self.tree.index(name)
        tags = ["odd"] if index % 2 else []
        if self.configured is not None and name in self.configured:
            tags.append("configured")
        self.tree.item(name, values=self.describe(name), tags=tags)
        self.controls.request()

    def click(self, event, editing=False):
        if event.state & 5 or self.tree.identify_region(event.x, event.y) != "cell":
            return
        name = self.tree.identify_row(event.y)
        if name:
            column = self.columns[int(self.tree.identify_column(event.x)[1:])-1]
            if editing == (column in self.editable):
                self.action(name, column)


class Overrides(ttk.Frame):
    def __init__(self, parent, names, widths, data, meta):
        super().__init__(parent)
        self.widths = widths
        self.values = {d["sig"]: d["val"] for d in data}
        self.inherited = meta.get("inherited_values", {})
        self.sources = meta.get("parent_sources", {})
        self.history, self.future = [], []
        self.field = None
        bar = ttk.Frame(self)
        bar.pack(fill="x")
        ttk.Label(bar, text="多选后批量设置").pack(side="left", padx=3)
        for label in ("0", "1", "清除"):
            ttk.Button(bar, text=label, width=5, command=lambda k=label: self.batch(k)).pack(side="left")
        ttk.Button(bar, text="撤销", width=5, command=self.undo).pack(side="right")
        ttk.Button(bar, text="重做", width=5, command=lambda: self.undo(True)).pack(side="right")
        self.signals = SignalList(self, dict.fromkeys([*self.values, *names]),
            {"输入信号":165, "位宽":54, "当前值":143, "来源":108, "置 0":48, "置 1":48, "更多":68, "清除":56},
            self.describe, self.click, buttons=("置 0","置 1","更多","清除"), editable=("当前值",),
            configured=self.values, height=13)
        self.signals.pack(fill="both", expand=True)
        tree = self.signals.tree
        for event in ("<Configure>", "<MouseWheel>", "<Button-4>", "<Button-5>", "<Button-1>"):
            tree.bind(event, self.finish, add="+")
        self.signals.query.trace_add("write", self.finish)
        self.signals.only.trace_add("write", self.finish)
        for button in (self.signals.prev, self.signals.next):
            button.bind("<ButtonPress-1>", self.finish)
        for child in tree.master.winfo_children():
            if isinstance(child, ttk.Scrollbar):
                child.bind("<ButtonPress-1>", self.finish)
        parent.winfo_toplevel().bind("<Control-z>", lambda _: self.undo())
        parent.winfo_toplevel().bind("<Control-y>", lambda _: self.undo(True))

    def describe(self, n):
        val = self.values.get(n)
        source = "默认" if val is None else "当前用例"
        if val is not None and val == self.inherited.get(n):
            source = self.sources.get(n, {}).get("class", "父类")
        return n, self.widths.get(n) or "?", val or "双击输入", source, "0", "1", "更多", "清除" if val else ""

    def write(self, changes, *, record=True):
        old = {n:self.values.get(n) for n, v in changes.items() if self.values.get(n) != v}
        if not old:
            return {}
        if record:
            self.history.append(old)
            self.future.clear()
        for n in old:
            if changes[n] is None:
                self.values.pop(n, None)
            else:
                self.values[n] = changes[n]
            self.signals.refresh(n)
        # Keep rows stationary during consecutive clicks. Re-group when filtering.
        if self.signals.only.get() and any(n not in self.values or old[n] is None for n in old):
            self.signals.filter()
        else:
            self.signals.update_count()
        return old

    def undo(self, redo=False):
        self.finish()
        src, dst = (self.future, self.history) if redo else (self.history, self.future)
        if src:
            dst.append(self.write(src.pop(), record=False))

    def batch(self, label):
        self.finish()
        self.write({n:self.inherited.get(n) if label=="清除" else literal(self.widths.get(n), int(label))
                    for n in self.signals.tree.selection()})

    def click(self, name, column):
        width = self.widths.get(name)
        self.finish()
        if column in ("置 0", "置 1"):
            self.write({name:literal(width, int(column[-1]))})
        elif column == "清除":
            self.write({name:self.inherited.get(name)})
        elif column == "当前值":
            tree = self.signals.tree
            bounds = tree.bbox(name, column)
            if not bounds:
                return
            self.field = ttk.Entry(tree, font="TkFixedFont")
            self.editing = name
            self.field.insert(0, self.values.get(name, ""))
            self.field.selection_range(0, "end")
            x, y, w, h = bounds
            self.field.place(x=x, y=y, width=w, height=h)
            self.field.bind("<Return>", self.finish)
            self.field.bind("<FocusOut>", self.finish)
            self.field.bind("<Escape>", lambda _: self.finish(cancel=True))
            self.field.focus_set()
        elif column == "更多":
            options = list(patterns(width))
            if width in (2, 3):
                options = [(str(i), literal(width, i)) for i in range(2, 2**width)] + options
            items = [(label, value[:18], lambda v=value: self.write({name:v})) for label, value in options]
            items.append(("指定值…", "", lambda: self.click(name, "当前值")))
            popup(self, name, items)

    def finish(self, *_, cancel=False):
        if self.field is None:
            return
        field, self.field = self.field, None
        value = field.get().strip()
        field.destroy()
        if not cancel:
            self.write({self.editing:value or self.inherited.get(self.editing)})

    def data(self):
        self.finish()
        return [dict(sig=n, val=v) for n,v in self.values.items()]
