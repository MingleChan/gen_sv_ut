"""Treeview cell controls, pooled by visible row rather than by data row."""
from tkinter import ttk

from .theme import PAL


def control_styles(style, dark):
    bg, fg, border = (("#243D63", "#D5E7FF", "#5075A7") if dark
                      else ("#EFF6FF", "#1849A9", "#A8C5F3"))
    style.configure("Cell.TButton", padding=0, anchor="center", background=bg,
                    foreground=fg, bordercolor=border, lightcolor=bg, darkcolor=bg)
    style.map("Cell.TButton", background=[("pressed", PAL["primary"]),
                                        ("active", "#325384" if dark else "#DBEAFE")],
              foreground=[("disabled", PAL["muted"]), ("pressed", "white")],
              bordercolor=[("active", PAL["primary"])])
    # Use Tk's own arrow element so this works even on fonts without triangle glyphs.
    style.layout("Menu.Cell.TButton", [("Button.border", {"sticky":"nswe", "children":[
        ("Combobox.downarrow", {"side":"right", "sticky":""}),
        ("Button.label", {"sticky":"nswe"})]})])
    style.configure("Menu.Cell.TButton", arrowcolor=fg, arrowsize=12)
    style.layout("Arrow.TLabel", [("Combobox.downarrow", {"sticky":"nswe"})])
    style.configure("Arrow.TLabel", background=PAL["head"], arrowcolor=PAL["fg"],
                    bordercolor=PAL["border"], lightcolor=PAL["head"],
                    darkcolor=PAL["head"], arrowsize=12)


class CellControls:
    def __init__(self, tree, xbar, ybar, columns, invoke, enabled=None):
        self.tree = tree
        self.columns = columns
        self.invoke = invoke
        self.enabled = enabled
        self.pool = {key: [] for key in columns}
        self.pending = None

        def scroll(bar, first, last):
            bar.set(first, last)
            self.request()

        tree.configure(xscrollcommand=lambda *args: scroll(xbar, *args),
                       yscrollcommand=lambda *args: scroll(ybar, *args))
        for event in ("<Map>", "<Configure>", "<B1-Motion>", "<ButtonRelease-1>", "<<ThemeChanged>>"):
            tree.bind(event, self.request, add="+")
        tree.bind("<Destroy>", self.destroy, add="+")

    def destroy(self, event):
        if self.pending:
            self.tree.after_cancel(self.pending)
            self.pending = None

    def request(self, *_):
        if self.columns and not self.pending and self.tree.winfo_ismapped():
            self.pending = self.tree.after_idle(self.draw)

    def create(self, col):
        tree = self.tree
        kind = self.columns[col]
        if kind == "combo":
            widget = ttk.Label(tree, style="Arrow.TLabel")
        else:
            style = "Menu.Cell.TButton" if kind == "menu" else "Cell.TButton"
            widget = ttk.Button(tree, takefocus=False, style=style, cursor="hand2",
                                command=lambda: self.activate(widget, col))

        def forward(event, sequence):
            args = dict(x=widget.winfo_x()+event.x, y=widget.winfo_y()+event.y,
                        state=event.state, time=event.time)
            if sequence == "<MouseWheel>":
                args["delta"] = event.delta
            tree.event_generate(sequence, **args)
            return "break"

        for ev in ("<MouseWheel>", "<Button-4>", "<Button-5>", "<Button-3>"):
            widget.bind(ev, lambda e, seq=ev: forward(e, seq))
        # A synthetic press on another widget breaks Tk's double-click tracking.
        # Handle the arrow locally, forwarding modified clicks for range selection.
        if kind == "combo":
            widget.bind("<Button-1>", lambda _: self.activate(widget, col, select_only=True))
            widget.bind("<Double-1>", lambda _: self.activate(widget, col))
        for modifier in ("Shift", "Control"):
            for ev in ("Button-1", "ButtonRelease-1"):
                widget.bind(f"<{modifier}-{ev}>", lambda e, seq=ev: forward(e, f"<{seq}>"))
        return widget

    def activate(self, widget, col, select_only=False):
        tree = self.tree
        iid = widget.item
        if tree.exists(iid):
            tree.focus_set()
            tree.focus(iid)
            tree.selection_set(iid)
            if not select_only:
                self.invoke(iid, col)

    def draw(self):
        self.pending = None
        tree = self.tree
        if not tree.winfo_ismapped():
            return
        width, height = tree.winfo_width(), tree.winfo_height()
        step = max(1, int(ttk.Style(tree).lookup("Treeview", "rowheight") or 16))
        # Some Tk builds identify off-screen rows under the column headers.
        rows = []
        for y in range(0, height+step, step):
            iid = tree.identify_row(min(y, height-1))
            while iid and (bounds := tree.bbox(iid)):
                rows.append((iid, bounds[1], bounds[3]))
                iid = tree.next(iid)
            if rows:
                break

        for col, widgets in self.pool.items():
            bounds = tree.bbox(rows[0][0], col) if rows else ()
            used = 0
            if bounds:
                x, _, w, _ = bounds
                combo = self.columns[col] == "combo"
                if combo:
                    x, w = x+w-21, 20
                else:
                    x, w = x+3, w-6
                visible = rows if x < width and x+w > 0 else ()
                for iid, y, h in visible:
                    label = "" if combo else tree.set(iid, col)
                    if not combo and not label:
                        continue
                    if used == len(widgets):
                        widgets.append(self.create(col))
                    widget = widgets[used]
                    used += 1
                    widget.item = iid
                    enabled = not self.enabled or self.enabled(iid, col)
                    state = (label, enabled, x, y, w, h)
                    if getattr(widget, "cell_state", None) != state:
                        widget.cell_state = state
                        if not combo:
                            widget.configure(text=label)
                            widget.state(["!disabled" if enabled else "disabled"])
                        widget.place(x=x, y=y+2, width=w, height=max(1, h-4))
            for spare in widgets[used:]:
                if spare.cell_state is not None:
                    spare.place_forget()
                    spare.cell_state = None
