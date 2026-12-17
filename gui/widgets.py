# -*- coding: utf-8 -*-
"""Reusable tkinter/ttk widgets: ToolTip, ScrollableFrame, GridTable, and split output panels."""

import copy
import time
import weakref
import tkinter as tk
from tkinter import font as tkfont
from tkinter import messagebox, ttk
from typing import Any, Callable, Dict, List, Optional

from .table_controls import CellControls
from .theme import PAL, get_font, make_card, sym


class ActionMenu(tk.Toplevel):
    """Short-lived menu with aligned shortcuts, also used for editor completions."""

    def __init__(self, owner, x, y, title, items, *, dark=None, code=False):
        super().__init__(owner)
        self.withdraw()
        self.overrideredirect(True)
        self.owner = owner
        self.code = code
        if dark is None:
            dark = PAL["card"] == "#222A38"
        if dark:
            bg, fg, border, muted = "#202B3C", "#E8EFFA", "#445471", "#ADBDD3"
            self.active, self.accent, self.danger = "#304C72", "#96D5FF", "#FFA59D"
        else:
            bg, fg, border, muted = "#FFFFFF", "#1C304A", "#CAD6E6", "#566B84"
            self.active, self.accent, self.danger = "#E7F1FF", "#1559AA", "#BC3535"
        self.bg, self.fg, self.muted = bg, fg, muted
        self.configure(bg=border)
        font = tkfont.nametofont("TkFixedFont" if code else "TkDefaultFont")
        hint = tkfont.nametofont("TkSmallCaptionFont")
        self.step = max(font.metrics("linespace"), hint.metrics("linespace")) + 11
        sw, sh = self.winfo_screenwidth(), self.winfo_screenheight()
        capacity = min(8 if code else len(items), 10, max(1, (sh-60)//self.step-1))
        name_width = font.measure(max((item[0] for item in items), key=len))
        hint_width = hint.measure(max((item[1] for item in items), key=len))
        self.width = min(sw-24, max(320 if code else 238, name_width+hint_width+66))
        c = self.canvas = tk.Canvas(self, bg=bg, width=self.width, bd=0, highlightthickness=0)
        c.pack(padx=1, pady=1)
        c.create_text(15, self.step//2, text=title, fill=muted, anchor="w", font=hint)
        self.counter = c.create_text(self.width-15, self.step//2, fill=muted, anchor="e", font=hint)
        c.create_line(12, self.step, self.width-12, self.step, fill=border)
        self.rows = []
        for i in range(capacity):
            top = self.step*(i+1)+4
            mid = top+self.step//2
            self.rows.append((
                c.create_rectangle(5, top, self.width-5, top+self.step, outline=""),
                c.create_text(15, mid, anchor="w", font=font),
                c.create_text(self.width-15, mid, anchor="e", font=hint)))
        self.set_items(x, y, items)
        c.bind("<Motion>", self.hover)
        for key, delta in [("<Down>",1),("<Up>",-1),("<Button-4>",-1),("<Button-5>",1)]:
            self.bind(key, lambda e, d=delta: self.move(d))
        self.bind("<MouseWheel>", lambda e: self.move(-1 if e.delta > 0 else 1))
        self.deiconify()
        self.lift()
        if code:
            # Keep keyboard focus and the insertion cursor in the editor.
            c.bind("<Button-1>", self.hover)
            return
        self.bind("<Escape>", lambda _: self.dismiss())
        self.bind("<FocusOut>", lambda _: self.dismiss())
        self.bind("<ButtonPress>", self.click)
        for key in ("<Return>", "<Tab>"):
            self.bind(key, lambda _: self.dismiss(True))
        self.update_idletasks()
        self.grab_set()
        self.focus_force()

    def set_items(self, x, y, items):
        self.items = items
        self.current = self.first = 0
        self.limit = min(len(items), len(self.rows))
        height = self.step*(self.limit+1)+8
        self.canvas.configure(height=height)
        self.paint()
        # Keep the popup on one side of the line as the list narrows.
        extent = self.step*(len(self.rows)+1)+8 if self.code else height
        if y+extent+8 > self.winfo_screenheight() and y >= height+self.step:
            y -= height + (self.step if self.code else 4)
        y = min(y, self.winfo_screenheight()-height-8)
        self.geometry(f"+{max(0,min(x,self.winfo_screenwidth()-self.width-8))}+{max(0,y)}")

    def paint(self):
        c = self.canvas
        count = f"{self.current+1} / {len(self.items)}" if self.code or len(self.items)>self.limit else ""
        c.itemconfigure(self.counter, text=count)
        for i, (rect, label, hint) in enumerate(self.rows, self.first):
            if i >= len(self.items):
                break
            name, shortcut = self.items[i][:2]
            active = i == self.current
            c.itemconfigure(rect, fill=self.active if active else self.bg)
            color = self.danger if name == "删除选中行" else self.accent if active else self.fg
            c.itemconfigure(label, text=name, fill=color)
            c.itemconfigure(hint, text=shortcut, fill=self.accent if active else self.muted)

    def move(self, delta):
        self.current = (self.current + delta) % len(self.items)
        self.first = min(self.current, max(self.first, self.current-self.limit+1))
        self.paint()
        return "break"

    def hover(self, event):
        row = (event.y_root-self.canvas.winfo_rooty()-4)//self.step-1
        if 0 <= row < self.limit and 0 <= event.x_root-self.canvas.winfo_rootx() < self.width:
            if self.current != self.first+row:
                self.current = self.first+row
                self.paint()
            return True
        return False

    def click(self, event):
        return self.dismiss(self.hover(event))

    def dismiss(self, invoke=False):
        if self.winfo_exists():
            self.grab_release()
            self.destroy()
            self.owner.focus_set()
            if invoke:
                self.items[self.current][2]()
        return "break"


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


class ScrollableFrame(ttk.Frame):
    """Vertically scrollable container whose inner frame tracks viewport width and auto-toggles its scrollbar."""

    def __init__(
        self, master, wheel_px: int = 40, bg: str = PAL["bg"],
        frame_style: str = "TFrame",
        on_scroll_change: Optional[Callable[[bool], None]] = None,
    ):
        super().__init__(master, style=frame_style)
        self._sb_visible = False
        self._wheel_px = wheel_px
        self._on_scroll_change = on_scroll_change
        self.canvas = tk.Canvas(
            self, bg=bg, bd=0, highlightthickness=0, yscrollincrement=1,
        )
        self.vsb = ttk.Scrollbar(self, orient="vertical", command=self.canvas.yview)
        self.canvas.configure(yscrollcommand=self.vsb.set)
        self.inner = ttk.Frame(self.canvas, style=frame_style)
        self._win_id = self.canvas.create_window((0, 0), window=self.inner, anchor="nw")

        self.canvas.grid(row=0, column=0, sticky="nsew")
        self.vsb.grid(row=0, column=1, sticky="ns", padx=(4, 0))
        self.vsb.grid_remove()
        self.columnconfigure(0, weight=1)
        self.rowconfigure(0, weight=1)

        self.inner.bind("<Configure>", self._on_content_configure)
        self.canvas.bind("<Configure>", self._on_canvas_configure)

        top = self.winfo_toplevel()
        for ev in ("<MouseWheel>", "<Button-4>", "<Button-5>"):
            top.bind(ev, self._on_wheel, add="+")

    @property
    def is_scrollable(self) -> bool:
        return self._sb_visible

    def _on_canvas_configure(self, event):
        if event.width > 1:
            self.canvas.itemconfigure(self._win_id, width=event.width)
        self._update_scroll()

    def _on_content_configure(self, _event=None):
        self._update_scroll()

    def refresh_scroll(self):
        self._update_scroll()

    def _update_scroll(self):
        if not self.winfo_exists():
            return
        content_h = self.inner.winfo_reqheight()
        content_w = max(self.canvas.winfo_width(), self.inner.winfo_reqwidth(), 1)
        view_h = self.canvas.winfo_height()
        sr_h = max(content_h, view_h, 1)
        self.canvas.configure(scrollregion=(0, 0, content_w, sr_h))
        need_sb = view_h > 1 and content_h > view_h + 1
        if need_sb != self._sb_visible:
            self._sb_visible = need_sb
            if need_sb:
                self.vsb.grid()
            else:
                self.vsb.grid_remove()
            if self._on_scroll_change:
                self._on_scroll_change(need_sb)
        if not need_sb:
            self.canvas.yview_moveto(0.0)
        elif view_h > 1 and self.canvas.canvasy(view_h) > sr_h:
            self.canvas.yview_moveto(max(0.0, (sr_h - view_h) / sr_h))

    def _is_descendant(self, widget) -> bool:
        if widget is None or isinstance(widget, str):
            return False
        cur = widget
        while cur is not None:
            if cur is self:
                return True
            cur = getattr(cur, "master", None)
        return False

    def _wheel_steps(self, event) -> int:
        num = getattr(event, "num", 0)
        if num == 4:
            return -self._wheel_px
        if num == 5:
            return self._wheel_px
        delta = getattr(event, "delta", 0)
        if delta == 0:
            return 0
        if abs(delta) >= 120:
            return int(-delta / 120) * self._wheel_px
        return int(-delta * max(self._wheel_px // 4, 1))

    def _on_wheel(self, event):
        if not self.winfo_exists():
            return
        w = getattr(event, "widget", None)
        if not self._is_descendant(w):
            return
        if isinstance(w, (ttk.Scrollbar, tk.Scrollbar)):
            return
        if isinstance(w, (tk.Text, ttk.Treeview)):
            try:
                top_f, bot_f = w.yview()
                if top_f > 0.0 or bot_f < 1.0:
                    return
            except tk.TclError:
                return
        if not self._sb_visible:
            return
        steps = self._wheel_steps(event)
        if steps:
            self.canvas.yview_scroll(steps, "units")

    def see_widget(self, widget):
        """Scroll just enough to bring a descendant widget into the visible viewport."""
        if widget is None or not widget.winfo_exists():
            return
        self.update_idletasks()
        self._update_scroll()
        if not self._sb_visible:
            return
        sr_h = max(self.inner.winfo_reqheight(), 1)
        view_h = self.canvas.winfo_height()
        if view_h <= 1 or sr_h <= view_h:
            return
        inner_y0 = self.inner.winfo_rooty()
        w_top = widget.winfo_rooty() - inner_y0
        w_bot = w_top + widget.winfo_height()
        vis_top = self.canvas.canvasy(0)
        vis_bot = vis_top + view_h
        if w_bot > vis_bot:
            target_top = min(w_bot - view_h + 8, sr_h - view_h)
            self.canvas.yview_moveto(max(0.0, target_top / sr_h))
        elif w_top < vis_top:
            target_top = max(w_top - 8, 0)
            self.canvas.yview_moveto(target_top / sr_h)


class Cell:
    """Keep unedited values in Python. Only open editors need Tcl traces."""
    __slots__ = ("table", "iid", "key", "value")

    def __init__(self, table, iid, key, value):
        self.table = weakref.ref(table)
        self.iid, self.key, self.value = iid, key, str(value)

    def get(self):
        return self.value

    def set(self, value):
        if self.value == str(value):
            return
        self.value = str(value)
        table = self.table()
        if table and self.iid in table.index:
            table.changed(table.index[self.iid], self.key)


class Row:
    def __init__(self):
        self.vars = {}
        self.extra = {}
        self.id = str(id(self))
        self.snapshot = None


class GridTable(ttk.Frame):
    """One transient editor shared by all rows and columns."""
    def __init__(self, master, columns, extras=None, on_change=None, on_add=None,
                 on_remove=None, confirm_remove=None, on_layout=None, unique=None,
                 first_label="", title="", hint="", show_top=True):
        super().__init__(master,style="Card.TFrame")
        self.columns, self.extras = columns, extras or {}
        self.on_change, self.on_layout = on_change, on_layout
        self.on_add, self.on_remove, self.confirm_remove = on_add, on_remove, confirm_remove
        self.rows, self.index, self.editor = [], {}, None
        self.revision = 0
        self._snapshot = None
        self.unique, self.first_label = unique, first_label
        self.auto_height = not show_top
        self.top = ttk.Frame(self,style="Card.TFrame")
        if show_top:
            self.top.pack(fill="x",pady=(0,7))
            ttk.Label(self.top,text=title,style="CardTitle.TLabel").pack(side="left",padx=(0,10))
            for label, fn in [("+ 新增",self.trigger_add),("复制",self.duplicate),("删除",self.delete)]:
                ttk.Button(self.top,text=label,width=6,command=fn).pack(side="left",padx=2)
        tree = self.tree = ttk.Treeview(self,show="headings",columns=[c['key'] for c in columns],height=3)
        for col in columns:
            tree.heading(col['key'],text=col['title'],anchor="w")
            tree.column(col['key'], width=col['width']*9, minwidth=min(136,col['width']*8),
                        stretch=col['kind'] != "button", anchor="center" if col['kind']=="button" else "w")
        y = ttk.Scrollbar(self,command=tree.yview)
        x = ttk.Scrollbar(self,orient="horizontal",command=tree.xview)
        x.pack(side="bottom",fill="x")
        y.pack(side="right",fill="y")
        tree.pack(fill="both",expand=True)
        tree.tag_configure('odd',background=PAL['zebra'])
        tree.tag_configure('new',background=PAL['new_row'])
        tree.bind("<Double-1>", self.double_click)
        tree.bind("<ButtonRelease-1>",self.action)
        tree.bind("<Return>",lambda _:self.edit_selected())
        tree.bind("<Delete>",lambda _:self.delete())
        tree.bind("<Control-d>",lambda _:self.duplicate())
        tree.bind("<<Paste>>",self.paste)
        tree.bind("<Configure>",lambda _:self.finish())
        for ev in ("<MouseWheel>","<Button-4>","<Button-5>","<Button-1>"):
            tree.bind(ev,lambda _:self.finish())
        tree.bind("<Button-3>",self.menu)
        self.actions = []
        self.tip = ttk.Label(self.top,text=hint,style="CardMuted.TLabel",width=1)
        self.tip.pack(side="right",fill="x",expand=True,padx=10)
        tree.bind("<Motion>",self.help)
        self.hint = hint
        tree.bind("<Leave>", self.leave)
        keys = {c["key"]:i for i,c in enumerate(columns)}
        controls = {c["key"]:("menu" if c.get("menu") else c["kind"])
                    for c in columns if c["kind"] in ("button","combo")}

        def enabled(iid, key):
            check = columns[keys[key]].get("enabled")
            return not check or check(self.index[iid])

        self.controls = CellControls(tree, x, y, controls,
                                     lambda iid,key:self.edit(self.index[iid],keys[key]), enabled)

    def leave(self, e):
        self._hover = None
        self.tip.configure(text=self.hint)

    def help(self,e):
        col = self.tree.identify_column(e.x)
        if col and col != getattr(self, "_hover", None):
            self._hover = col
            self.tip.configure(text=self.columns[int(col[1:])-1].get('tip',''))

    def selected(self):
        return [self.index[k] for k in self.tree.selection()]

    def menu(self,e):
        self.finish()
        k = self.tree.identify_row(e.y)
        if k and k not in self.tree.selection():
            self.tree.selection_set(k)
        items = [("新增一行", "", self.trigger_add), ("编辑", "Enter", self.edit_selected),
                 ("复制行", "Ctrl+D", self.duplicate), ("粘贴多行", "Ctrl+V", self.paste)]
        items.extend((label, "", fn) for label, fn in self.actions)
        items.append(("删除选中行", "Delete", self.delete))
        ActionMenu(self.tree, e.x_root, e.y_root, f"表格操作   ·   已选 {len(self.selected())} 行", items)

    def double_click(self, e):
        self.finish()
        if self.tree.identify_region(e.x,e.y) == "separator":
            i = int(self.tree.identify_column(e.x)[1:])-1
            self.tree.column(self.columns[i]["key"],width=self.columns[i]["width"]*9)
            self.controls.request()
            return "break"
        self.action(e, editing=True)

    def action(self, e, editing=False):
        if e.state & 5 or self.tree.identify_region(e.x,e.y) != "cell":
            return
        k = self.tree.identify_row(e.y)
        if k in self.index and self.tree.selection() == (k,):
            i = int(self.tree.identify_column(e.x)[1:])-1
            kind = self.columns[i]["kind"]
            if (editing and kind in ("entry", "combo")) or (not editing and kind=="button"):
                self.edit(self.index[k], i)

    def edit_selected(self):
        if rows := self.selected():
            self.edit(rows[0],0)

    def finish(self,*_):
        if self.editor:
            w,self.editor = self.editor,None
            w.destroy()

    def edit(self,row,i):
        self.finish()
        col = self.columns[i]
        if col['kind']=='button' or 'command' in col:
            if col.get("enabled",lambda _:True)(row):
                col['command'](row)
            return
        if col['kind']=='label':
            return
        key = col['key']
        if key=='val' and 'typ' in row.vars and row.vars['typ'].get()=='rand':
            return
        bounds = self.tree.bbox(row.id,key)
        if not bounds:
            self.tree.see(row.id)
            self.tree.update_idletasks()
            bounds = self.tree.bbox(row.id,key)
        if not bounds:
            return
        if bounds[0]<0 or bounds[0]+bounds[2]>self.tree.winfo_width():
            total=sum(self.tree.column(c["key"],"width") for c in self.columns)
            left=sum(self.tree.column(c["key"],"width") for c in self.columns[:i])
            self.tree.xview_moveto(left/max(total,1))
            self.tree.update_idletasks()
            bounds=self.tree.bbox(row.id,key)
            if not bounds:
                return
        original = row.vars[key].get()
        var = row.vars[key] = tk.StringVar(self, value=original)
        trace = var.trace_add("write", lambda *_: self.changed(row, key))

        def detach(_):
            var.trace_remove("write", trace)
            row.vars[key] = Cell(self, row.id, key, var.get())

        if col['kind']=='combo':
            w = ttk.Combobox(self.tree, textvariable=var, state='readonly',
                             postcommand=lambda: w.configure(values=col['values']()))
            w.bind("<<ComboboxSelected>>",lambda _:self.tree.focus_set())
        else:
            w = ttk.Entry(self.tree,textvariable=var,font="TkFixedFont")
        if self.tree.tag_has("new", row.id):
            w.configure(style="New."+w.winfo_class())
        self.editor = w
        x,y,width,height = bounds
        w.place(x=x,y=y,width=width,height=height)
        w.lift()
        w.selection_range(0,"end")
        w.focus_set()
        def next_field(_):
            self.finish()
            editable = [j for j,c in enumerate(self.columns) if c['kind'] in ('entry','combo')]
            self.edit(row, next((j for j in editable if j>i), editable[0]))
            return "break"
        w.bind("<Tab>",next_field)
        w.bind("<Escape>",lambda _:(var.set(original),self.tree.focus_set()))
        w.bind("<Return>",lambda _:self.tree.focus_set())
        def lost_focus(_):
            if self.editor is w and not w.instate(["pressed"]):
                self.finish()
        w.bind("<FocusOut>",lost_focus)
        if i==0 and self.unique:
            def validate(*_):
                if row.id not in self.index:
                    return
                if original == var.get():
                    return
                name=self.unique(var.get())
                if name and any(other!=row and self.unique(other.vars[key].get())==name for other in self.rows):
                    var.set(original)
                    messagebox.showwarning("重复",f"{self.first_label}{name} 已存在",parent=self)
            w.bind("<Destroy>",validate)
        w.bind("<Destroy>", detach, add="+")
        w.bind("<<Paste>>", self.paste)
        w.bind("<Control-d>",lambda _:self.duplicate())

    def trigger_add(self):
        row = self.add_row()
        if self.on_add:
            self.on_add(row)
        self.mark_new(row)
        self.after_idle(lambda:self.edit(row,0) if row.id in self.index else None)
        return row

    def mark_new(self, row):
        self.tree.item(row.id, tags=("new",))
        self.tree.selection_set(row.id)
        self.tree.focus(row.id)
        self.tree.see(row.id)

    def clear_marks(self):
        marked = set(self.tree.tag_has("new"))
        if marked:
            for i, row in enumerate(self.rows):
                if row.id in marked:
                    self.tree.item(row.id, tags=("odd" if i % 2 else "even",))

    def add_row(self,values=None,_batch=False):
        values = values or {}
        row = Row()
        row.extra = {k:copy.deepcopy(values.get(k,v)) for k,v in self.extras.items()}
        for c in self.columns:
            if c['kind'] in ('entry','combo'):
                key = c['key']
                row.vars[key] = Cell(self, row.id, key, values.get(key, ""))
        self.rows.append(row)
        self.invalidate(row)
        self.index[row.id] = row
        self.tree.insert('', 'end', iid=row.id, values=self.values(row),
                         tags=('odd' if len(self.rows)%2==0 else 'even',))
        if not _batch:
            self.layout()
        return row

    def invalidate(self, row=None):
        self.revision += 1
        self._snapshot = None
        if row:
            row.snapshot = None

    def snapshot(self):
        # Read-only undo state. Reuse unchanged tables and unchanged row dictionaries.
        if self._snapshot is None:
            for row in self.rows:
                if row.snapshot is None:
                    row.snapshot = {k: v.get() for k, v in row.vars.items()}
                    row.snapshot.update(copy.deepcopy(row.extra))
            self._snapshot = [row.snapshot for row in self.rows]
        return self._snapshot

    def update_rows(self, updates):
        """Apply a completed preset as one event, including multi-row edits."""
        self.finish()
        for row, fields in updates:
            for key, value in fields.items():
                row.vars[key].value = str(value)
            self.invalidate(row)
            self.refresh(row)
        self.event_generate("<<RowsChanged>>")

    def changed(self,row,key):
        if row.id in self.index:
            self.invalidate(row)
            if self.on_change:
                self.on_change(row,key)
            self.refresh(row)
            self.event_generate("<<RowsChanged>>")

    def duplicate(self):
        if not (rows:=self.selected()):
            return
        row = rows[0]
        data = {k:v.get() for k,v in row.vars.items()}
        if 'name' in data:
            names = {r.vars['name'].get() for r in self.rows}
            data['name'] += '_copy'
            while data['name'] in names:
                data['name'] += '2'
        else:
            data['sig'] = ''
        new = self.add_row(dict(data,custom=row.extra.get('custom',[]),rm_code=row.extra.get('rm_code','')))
        self.mark_new(new)
        self.edit(new,0)
        return 'break'

    def paste(self,event=None):
        try:
            lines = self.clipboard_get().strip("\r\n").splitlines()
        except tk.TclError:
            return
        if not lines or len(lines)==1 and "\t" not in lines[0]:
            return
        keys = [c['key'] for c in self.columns if c['kind'] in ('entry','combo')]
        items = [s.split('\t') for s in lines if s.strip()]
        if any(len(row)>len(keys) for row in items):
            messagebox.showwarning("无法粘贴","列数过多，请按表头顺序复制数据")
        elif messagebox.askokcancel("粘贴表格",f"追加 {len(items)} 行？\n"+"\n".join(lines[:5]),parent=self):
            self.extend([dict(zip(keys,row)) for row in items], highlight=True)
        return "break"

    def delete(self):
        self.finish()
        removed = set()
        for row in self.selected():
            if self.confirm_remove and not self.confirm_remove(row):
                continue
            self.tree.delete(row.id)
            removed.add(row.id)
            del self.index[row.id]
            if self.on_remove:
                self.on_remove(row)
        self.rows[:] = [r for r in self.rows if r.id not in removed]
        self.invalidate()
        self.layout()

    def values(self, row):
        return [c['text'](row) if 'text' in c else row.vars[c['key']].get() for c in self.columns]

    def refresh(self,changed=None):
        self.controls.request()
        for r in ([changed] if changed else self.rows):
            self.tree.item(r.id, values=self.values(r))

    def get_data(self):
        data = [{k:v.get() for k,v in r.vars.items()} for r in self.rows]
        if self.extras:
            for item, row in zip(data, self.rows):
                item.update(copy.deepcopy(row.extra))
        return data

    def set_data(self,data):
        self.finish()
        self.tree.delete(*self.tree.get_children())
        self.rows.clear()
        self.invalidate()
        self.index.clear()
        self.extend(data)

    def layout(self):
        self.controls.request()
        if self.auto_height:
            self.tree.configure(height=max(2,min(len(self.rows),12)))
        if self.on_layout:
            if self.auto_height:
                self.after_idle(self.on_layout)
            else:
                self.on_layout()

    def extend(self, data, highlight=False):
        start = len(self.rows)
        for d in data:
            self.add_row(d,_batch=True)
        if highlight and len(self.rows) > start:
            for row in self.rows[start+1:]:
                self.tree.item(row.id, tags=("new",))
            self.mark_new(self.rows[start])
        self.layout()

    def sync_data(self, old, new):
        """Reuse unchanged rows, selection and scroll position."""
        key = self.columns[0]["key"]
        selected = {r.vars[key].get() for r in self.selected()}
        position = self.tree.yview()[0]
        rows = self.rows[:]
        keep = {row.id for row, a, b in zip(rows, old, new) if a == b}
        for row in rows:
            if row.id not in keep:
                self.tree.delete(row.id)
                del self.index[row.id]
        self.rows.clear()
        self.invalidate()
        for i, values in enumerate(new):
            if i < len(rows) and rows[i].id in keep:
                self.rows.append(rows[i])
            else:
                row = self.add_row(values, _batch=True)
                self.tree.move(row.id, "", i)
                if values.get(key) in selected:
                    self.tree.selection_add(row.id)
        self.tree.yview_moveto(position)
        self.controls.request()


class OutputPanels(tk.PanedWindow):
    """Keep both panes usable after switching views, including on narrow windows."""

    def __init__(self, master):
        super().__init__(master, orient="horizontal", bd=0, sashwidth=6, relief="flat")
        self.term_offset = 0
        self.auto_scroll = tk.BooleanVar(value=True)
        self.log_panel, self.log_text = self._make_log_panel()
        self.run_panel, self.run_text = self._make_term_panel()
        self.select_view("双栏")
        self.bind("<Map>", self._split)

    def select_view(self, view):
        for child in self.panes():
            self.forget(child)
        if view != "终端":
            self.add(self.log_panel, minsize=200, stretch="always")
        if view != "操作":
            self.add(self.run_panel, minsize=200, stretch="always")
        if view == "双栏":
            self.after_idle(self._split)

    def _split(self, event=None):
        if self.winfo_width() > 400 and len(self.panes()) == 2:
            self.sash_place(0, int(self.winfo_width() * 0.4), 0)

    def clear_text(self, t: tk.Text):
        if t is self.run_text:
            self.term_offset += int(t.index("end-1c").split(".")[0])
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
        if int(t.index("end-1c").split(".")[0]) > 12000:
            self.term_offset += int(t.index("end-10001lines").split(".")[0]) - 1
            t.delete("1.0","end-10001lines")
        if self.auto_scroll.get():
            t.see("end")
        t.configure(state="disabled")
