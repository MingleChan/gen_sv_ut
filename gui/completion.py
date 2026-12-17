"""Non-modal Tab and Enter completion for the RM editor."""

import re

from .rm_symbols import RMNames
from .widgets import ActionMenu


class RMCompletion:
    delay = 120

    def __init__(self, text, inputs, outputs, multicycle, dark, *, macros=(), params=(), rtype=""):
        self.text, self.dark = text, dark
        self.timer = self.menu = self.context = None
        self.accepted = None
        self.names = RMNames(inputs, outputs, multicycle, macros, params, rtype)

        # Observe the edit before SyntaxHighlighter clears the modified flag.
        text.bind("<<Modified>>", self.changed, add="+")
        text.bind("<Tab>", self.accept)
        text.bind("<Escape>", self.escape)
        for key, delta in (("<Up>", -1), ("<Down>", 1)):
            text.bind(key, lambda e, d=delta: self.move(d))
        for event in ("<FocusOut>", "<Destroy>", "<Unmap>", "<Configure>",
                      "<ButtonPress>", "<MouseWheel>", "<Left>", "<Right>",
                      "<Home>", "<End>", "<Prior>", "<Next>", "<<Selection>>"):
            text.bind(event, self.hide, add="+")
        win = text.winfo_toplevel()
        win.bind("<Configure>", lambda e: self.hide() if e.widget is win else None, add="+")
        win.bind("<ButtonPress>", self.hide, add="+")

    def cancel(self):
        if self.timer is not None:
            self.text.after_cancel(self.timer)
            self.timer = None

    def hide(self, event=None):
        self.cancel()
        if self.menu is not None:
            self.menu.destroy()
            self.menu = None
        self.context = None

    def escape(self, event):
        if self.timer or self.menu:
            self.hide()
            return "break"

    def changed(self, event):
        t = self.text
        if not t.edit_modified():
            return
        accepted, self.accepted = self.accepted, None
        if t.focus_get() is not t or accepted == t.index("insert"):
            return
        self.cancel()
        if not re.match(r"[\w.$`:]", t.get("insert-1c", "insert")):
            self.hide()
            return
        self.timer = t.after(self.delay, self.refresh, t.index("insert"))

    def lookup(self):
        t = self.text
        if t.tag_ranges("sel") or t.focus_get() is not t:
            return
        result = self.names.lookup(t.get("1.0", "insert"))
        if result:
            prefix, items = result
            return t.index(f"insert-{len(prefix)}c"), prefix, items

    def refresh(self, cursor):
        self.timer = None
        t = self.text
        if cursor != t.index("insert") or not (result := self.lookup()):
            self.hide()
            return
        start, prefix, items = result
        box = t.bbox(start) or t.bbox("insert")
        if not box:
            self.hide()
            return
        x, y, _, h = box
        x, y = t.winfo_rootx()+x, t.winfo_rooty()+y+h+3
        if self.menu:
            self.menu.set_items(x, y, items)
        else:
            self.menu = ActionMenu(t, x, y, "RM 补全   ·   Tab / Enter", items, dark=self.dark.get(), code=True)
        self.context = (start, prefix)

    def move(self, delta):
        if self.menu:
            if self.timer:
                self.cancel()
                self.refresh(self.text.index("insert"))
            if self.menu:
                return self.menu.move(delta)
        self.hide()

    def accept(self, event):
        if event.state & 0x0005:  # Keep Shift+Tab and Ctrl+Tab traversal.
            self.hide()
            return
        # A fast Tab must resolve the latest prefix even during debounce.
        result = self.lookup()
        if not result:
            self.hide()
            return
        start, prefix, items = result
        name = items[0][0]
        if self.menu and self.context == (start, prefix):
            selected = self.menu.current
            if selected < len(items):
                name = items[selected][0]
        self.hide()
        t = self.text
        suffix = re.match(r"[\w$]*", t.get("insert", "insert lineend"))[0]
        t.edit_separator()
        t.replace("insert", f"insert+{len(suffix)}c", name[len(prefix):])
        self.accepted = t.index("insert")
        t.edit_separator()
        t.see("insert")
        return "break"
