"""Read-only comparison of the current files and the proposed generation batch."""

from collections import defaultdict
from dataclasses import dataclass
from difflib import SequenceMatcher
import tkinter as tk
from tkinter import font, ttk

from .dialogs import place_dialog
from .theme import PAL
from .widgets import ToolTip


@dataclass(frozen=True)
class Line:
    old: int = 0
    new: int = 0
    text: str = ""
    tag: str = ""
    spans: tuple = ()


def _changed_spans(old, new):
    # Bound the character diff on very long generated lines.
    if len(old) * len(new) > 65536 or old.lstrip().startswith("//") != new.lstrip().startswith("//"):
        return (), ()
    # Shared indentation doesn't make an unrelated replacement a useful pair.
    matcher = SequenceMatcher(None, old, new, autojunk=False)
    indent = min(len(s) - len(s.lstrip()) for s in (old, new))
    matched = sum(block.size for block in matcher.get_matching_blocks()) - indent
    if matched * 4 < len(old) + len(new) - 2 * indent:
        return (), ()
    edits = matcher.get_opcodes()
    return (tuple((a, b) for op, a, b, _, _ in edits if op != "equal" and a < b),
            tuple((c, d) for op, _, _, c, d in edits if op != "equal" and c < d))


def _opcodes(old, new):
    # Isolate the edited region first. Otherwise repeated generated lines can
    # make SequenceMatcher report the entire suffix as a replacement.
    start = 0
    end, stop = len(old), len(new)
    while start < min(end, stop) and old[start] == new[start]:
        start += 1
    while min(end, stop) > start and old[end-1] == new[stop-1]:
        end -= 1
        stop -= 1
    if start:
        yield "equal", 0, start, 0, start
    matcher = SequenceMatcher(None, old[start:end], new[start:stop], autojunk=stop-start > 2000)
    for op, a, b, c, d in matcher.get_opcodes():
        yield op, start+a, start+b, start+c, start+d
    if end < len(old):
        yield "equal", end, len(old), stop, len(new)


class FileDiff:
    def __init__(self, before, after):
        self.status = "新增" if before is None else "删除" if after is None else "修改"
        self.old = (before or "").splitlines(keepends=True)
        self.new = (after or "").splitlines(keepends=True)
        self.ops = list(_opcodes(self.old, self.new))
        self.added = sum(d - c for op, _, _, c, d in self.ops if op != "equal")
        self.removed = sum(b - a for op, a, b, _, _ in self.ops if op != "equal")

    def layout(self, split, full):
        """Build synchronized rows and 1-based navigation targets in either mode."""
        left, right, targets = [], [], []
        for op, a, b, c, d in self.ops:
            if op == "equal":
                head = 3 if a or c else 0
                tail = 3 if b < len(self.old) or d < len(self.new) else 0
                hidden = b - a - head - tail
                for i in range(b - a):
                    if not full and hidden > 1 and head <= i < head + hidden:
                        if i != head:
                            continue
                        line = Line(text=f"...  已折叠 {hidden} 行  ...", tag="gap")
                    else:
                        line = Line(a+i+1, c+i+1, self.old[a+i].rstrip("\n"))
                    left.append(line)
                    if split:
                        right.append(line)
                continue

            targets.append(len(left) + 1)
            minus, plus = [], []
            for i in range(max(b-a, d-c)):
                old = self.old[a+i] if a+i < b else None
                new = self.new[c+i] if c+i < d else None
                cut, add = (), ()
                if old is not None and new is not None:
                    cut, add = _changed_spans(old.rstrip("\n"), new.rstrip("\n"))
                if old is not None:
                    minus.append(Line(a+i+1, 0, self._display(old), "-", cut))
                if new is not None:
                    plus.append(Line(0, c+i+1, self._display(new), "+", add))
            left.extend(minus)
            if split:
                blank = Line(tag="blank")
                left.extend([blank] * max(0, len(plus) - len(minus)))
                right.extend(plus)
                right.extend([blank] * max(0, len(minus) - len(plus)))
            else:
                left.extend(plus)
        return ([left, right] if split else [left]), targets

    @staticmethod
    def _display(line):
        return line[:-1] if line.endswith("\n") else line + "   [末尾无换行]"


def snapshot(root, changes):
    files = {}
    for key, after in changes.items():
        path = root / key
        before = path.read_text(encoding="utf8") if path.is_file() else None
        if before != after:
            files[key] = FileDiff(before, after)
    return files


# Row background, emphasized characters and foreground for each direction.
_LIGHT = {"+": ("#E2F7EA", "#92E5B2", "#11623F"), "-": ("#FDEBED", "#FFB9BF", "#952337")}
_DARK = {"+": ("#143D34", "#226348", "#B2F4CE"), "-": ("#4A2936", "#8B374A", "#FFD1D5")}


class CodePane(ttk.Frame):
    """Code and its fixed line numbers have the same font, spacing and row count."""
    def __init__(self, parent, title, lines, side, digits, code_font):
        super().__init__(parent, style="Card.TFrame")
        ttk.Label(self, text=title, style="HeadTitle.TLabel", padding=(10, 6)).pack(fill="x")
        hbar = ttk.Scrollbar(self, orient="horizontal")
        hbar.pack(side="bottom", fill="x")
        options = dict(height=1, wrap="none", font=code_font, relief="flat", bd=0,
                       highlightthickness=0, padx=6, pady=4, spacing1=2, spacing3=2)
        width = digits + 2 if side else 2 * digits + 4
        self.gutter = tk.Text(self, width=width, takefocus=False, cursor="arrow", **options)
        self.gutter.pack(side="left", fill="y")
        self.text = tk.Text(self, width=1, xscrollcommand=hbar.set, **options)
        self.text.pack(side="left", fill="both", expand=True)
        hbar.configure(command=self.text.xview)
        # Avoid a second independently scrollable Text on the line numbers.
        self.gutter.bindtags((str(self.gutter), str(self.winfo_toplevel())))
        self.gutter.bind("<MouseWheel>", lambda e: self.text.event_generate("<MouseWheel>", delta=e.delta))
        for key in ("<Button-4>", "<Button-5>"):
            self.gutter.bind(key, lambda _, k=key: self.text.event_generate(k))
        numbers = []
        ranges = defaultdict(list)
        for n, row in enumerate(lines, 1):
            old = f"{row.old or '':>{digits}}"
            new = f"{row.new or '':>{digits}}"
            label = old if side == "old" else new if side == "new" else old + "  " + new
            numbers.append(label + " " + (row.tag if row.tag in ("+", "-") else " "))
            if row.tag:
                ranges[row.tag].extend((f"{n}.0", f"{n+1}.0"))
            for a, b in row.spans:
                ranges[row.tag+"strong"].extend((f"{n}.{a}", f"{n}.{b}"))
        self.gutter.insert("1.0", "\n".join(numbers) + "\n")
        self.text.insert("1.0", "\n".join(row.text for row in lines) + "\n")
        for tag, indices in ranges.items():
            for start in range(0, len(indices), 1000):
                batch = indices[start:start+1000]
                self.text.tag_add(tag, *batch)
                if not tag.endswith("strong"):
                    self.gutter.tag_add(tag, *batch)
        self.text.configure(state="disabled")
        self.gutter.configure(state="disabled")
        self.measure()

    def measure(self):
        # Tk estimates offscreen heights without spacing until it lays out the
        # lines. Resolve them before sharing scrollbar fractions across widgets.
        for box in (self.text, self.gutter):
            box.count("1.0", "end", "update", "ypixels")

    def recolor(self, colors):
        self.text.configure(bg=PAL["card"], fg=PAL["fg"])
        self.gutter.configure(bg=PAL["card_alt"], fg=PAL["muted"])
        for box in (self.text, self.gutter):
            for tag, (bg, strong, fg) in colors.items():
                box.tag_configure(tag, background=bg, foreground=fg)
                box.tag_configure(tag+"strong", background=strong)
                box.tag_raise(tag+"strong")
            box.tag_configure("gap", background=PAL["head"], foreground=PAL["muted"])
            box.tag_configure("blank", background=PAL["bg"])
            box.tag_raise("sel")
        self.gutter.tag_configure("current", background=PAL["primary"], foreground="white")
        self.gutter.tag_raise("current")


class DiffPreview(tk.Toplevel):
    def __init__(self, parent, files):
        super().__init__(parent)
        self.withdraw()
        self.title("预览差异")
        self.bind("<Escape>", lambda _: self.destroy())
        if not files:
            ttk.Label(self, text="无变化，当前文件与生成结果一致。", padding=26).pack()
            place_dialog(self, parent)
            return
        self.files = files
        self.current = None
        self.panes = []
        self.index = 0
        self.targets = []
        self.full = tk.BooleanVar(self, False)
        self.mode = None
        width = min(1440, self.winfo_screenwidth()-48)
        self.wide = width >= 1100
        self.code_font = font.nametofont("TkFixedFont").copy()
        self.code_font.configure(size=max(10, self.code_font.cget("size")))
        for key, delta in (("plus", 1), ("equal", 1), ("minus", -1)):
            self.bind(f"<Control-{key}>", lambda _, n=delta: self.zoom(n))
        self.minsize(760, 360)

        head = ttk.Frame(self, style="Card.TFrame", padding=(14, 10))
        head.pack(fill="x")
        ttk.Label(head, text=f"变更概览    {len(files)} 个文件", style="CardTitle.TLabel").pack(side="left")
        self.totals = {}
        for sign, count in (("+", sum(f.added for f in files.values())),
                            ("-", sum(f.removed for f in files.values()))):
            label = ttk.Label(head, text=f"{sign}{count} 行", style="CardTitle.TLabel")
            label.pack(side="left", padx=(16, 0))
            self.totals[sign] = label
        ttk.Button(head, text="关闭", width=5, command=self.destroy).pack(side="right")
        ttk.Label(head, text="只读预览，尚未写入", style="CardMuted.TLabel").pack(side="right", padx=12)
        body = ttk.Panedwindow(self, orient="horizontal")
        body.pack(fill="both", expand=True, padx=8, pady=8)
        rail = ttk.Frame(body, width=294)
        rail.pack_propagate(False)
        body.add(rail, weight=0)
        self.tree = ttk.Treeview(rail, columns=("状态", "文件", "增加", "删除"),
                                 show="headings", selectmode="browse")
        for name, w in zip(self.tree["columns"], (50, 135, 46, 46)):
            anchor = "w" if name == "文件" else "center"
            self.tree.heading(name, text=name, anchor=anchor)
            self.tree.column(name, width=w, minwidth=40, anchor=anchor, stretch=name == "文件")
        for key, diff in files.items():
            self.tree.insert("", "end", iid=key, values=(
                diff.status, key.rsplit("/", 1)[-1],
                f"+{diff.added}" if diff.added else "", f"-{diff.removed}" if diff.removed else ""))
        for axis, orient, side, fill in (("y", "vertical", "right", "y"), ("x", "horizontal", "bottom", "x")):
            bar = ttk.Scrollbar(rail, orient=orient, command=getattr(self.tree, axis+"view"))
            bar.pack(side=side, fill=fill)
            self.tree.configure(**{axis+"scrollcommand": bar.set})
        self.tree.pack(fill="both", expand=True)

        detail = ttk.Frame(body, style="Card.TFrame")
        body.add(detail, weight=1)
        tools = ttk.Frame(detail, style="Card.TFrame", padding=(9, 6))
        tools.pack(fill="x")
        self.modes = {}
        for split, label in ((False, "统一"), (True, "并排")):
            btn = ttk.Button(tools, text=label, width=4, command=lambda s=split: self.choose_mode(s))
            btn.pack(side="right", padx=1)
            self.modes[split] = btn
        ttk.Checkbutton(tools, text="显示全文", variable=self.full, command=self.render).pack(side="right", padx=10)
        self.path = ttk.Label(tools, width=1, style="CardTitle.TLabel")
        self.path_tip = ToolTip(self.path, "")
        self.path.pack(side="left", fill="x", expand=True)
        nav = ttk.Frame(detail, style="Card.TFrame", padding=(9, 0, 9, 7))
        nav.pack(fill="x")
        self.counter = ttk.Label(nav, style="Card.TLabel")
        self.counter.pack(side="left", padx=(0, 10))
        self.buttons = []
        for label, delta, key in (("上一处", -1, "<Shift-F7>"), ("下一处", 1, "<F7>")):
            btn = ttk.Button(nav, text=label, width=6, command=lambda n=delta: self.jump(n))
            btn.pack(side="left", padx=2)
            self.buttons.append(btn)
            self.bind(key, lambda _, n=delta: self.jump(n))
        ttk.Label(nav, text="Shift+F7 / F7", style="CardMuted.TLabel").pack(side="left", padx=7)
        for label, delta in (("A+", 1), ("A-", -1)):
            ttk.Button(nav, text=label, width=3, command=lambda n=delta: self.zoom(n)).pack(side="right", padx=1)
        self.view = ttk.Frame(detail)
        self.view.pack(fill="both", expand=True)
        self.view.bind("<Configure>", self.resize)
        self.tree.bind("<<TreeviewSelect>>", self.select)
        self.bind("<<ThemeChanged>>", self.recolor)
        first = next(iter(files))
        place_dialog(self, parent, width=width, height=min(820, self.winfo_screenheight()-100))
        self.tree.selection_set(first)
        self.tree.focus(first)
        self.select()

    def select(self, event=None):
        keys = self.tree.selection()
        if keys and self.current != keys[0]:
            self.current = keys[0]
            self.path.configure(text=self.current)
            self.path_tip.text = self.current
            self.index = 0
            self.render()

    def zoom(self, delta):
        self.code_font.configure(size=max(7, min(22, self.code_font.cget("size") + delta)))
        for pane in self.panes:
            pane.measure()
        return "break"

    @property
    def split(self):
        if self.mode is not None:
            return self.mode
        return self.wide and self.files[self.current].status == "修改"

    def resize(self, event):
        previous = self.split
        self.wide = event.width >= 800
        if self.split != previous:
            self.render()

    def choose_mode(self, split):
        previous = self.split
        self.mode = split
        if previous != split:
            self.render()

    def recolor(self, event=None):
        if event and event.widget is not self:
            return
        colors = _DARK if PAL["card"] == "#222A38" else _LIGHT
        for sign, label in self.totals.items():
            label.configure(foreground=colors[sign][2])
        for pane in self.panes:
            pane.recolor(colors)

    def render(self):
        for child in self.view.winfo_children():
            child.destroy()
        self.panes = []
        for split, button in self.modes.items():
            button.configure(style="Primary.TButton" if split == self.split else "TButton")
        diff = self.files[self.current]
        columns, self.targets = diff.layout(self.split, self.full.get())
        for button in self.buttons:
            button.configure(state="normal" if len(self.targets) > 1 else "disabled")
        if not self.targets:
            self.recolor()
            self.counter.configure(text=diff.status + "空文件")
            return
        self.scroll = ttk.Scrollbar(self.view, command=self.scroll_all)
        self.scroll.pack(side="right", fill="y")
        code = ttk.Frame(self.view)
        code.pack(fill="both", expand=True)
        code.rowconfigure(0, weight=1)
        headers = [("old", "当前文件"), ("new", "生成后")] if self.split else [("", "原行    新行       统一差异")]
        digits = max(3, len(str(max(len(diff.old), len(diff.new)))))
        for i, (side, title) in enumerate(headers):
            code.columnconfigure(i, weight=1, uniform="code")
            pane = CodePane(code, title, columns[i], side, digits, self.code_font)
            pane.grid(row=0, column=i, sticky="nsew", padx=(i, 0))
            pane.text.configure(yscrollcommand=lambda top, bottom, p=pane: self.sync(p, top, bottom))
            self.panes.append(pane)
        self.recolor()
        self.jump(0)

    def scroll_all(self, *args):
        self.panes[0].text.yview(*args)

    def sync(self, source, top, bottom):
        self.scroll.set(top, bottom)
        for pane in self.panes:
            pane.gutter.yview_moveto(top)
            if pane is not source and abs(pane.text.yview()[0] - float(top)) > 1e-8:
                pane.text.yview_moveto(top)

    def jump(self, delta):
        if not self.targets:
            return
        self.index = (self.index + delta) % len(self.targets)
        line = self.targets[self.index]
        self.counter.configure(text=f"第 {self.index+1} / {len(self.targets)} 处")
        for pane in self.panes:
            pane.gutter.tag_remove("current", "1.0", "end")
            pane.gutter.tag_add("current", f"{line}.0", f"{line+1}.0")
            pane.text.yview(f"{max(1, line-3)}.0")
        return "break"
