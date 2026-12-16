"""Non-modal, Tab-only member completion for the RM editor."""

from bisect import bisect_left
import re

from .widgets import ActionMenu


_MEMBER = re.compile(r"\b(in_txn|exp_txn|win\s*\[\s*\d+\s*\])\s*\.\s*(\w*)$")
_TOKEN = re.compile(r'//|/\*|\*/|"(?:\\.|[^"\\])*"?')


class RMCompletion:
    delay = 120

    def __init__(self, text, inputs, outputs, multicycle, dark):
        self.text, self.dark = text, dark
        self.timer = self.menu = self.context = None
        self.accepted = None
        # Sorted (name, kind) tuples let a prefix lookup reuse the same
        # labels without scanning every port or building per-item callbacks.
        self.inputs = sorted({(n, "输入") for n in inputs})
        self.outputs = sorted({(n, "输出") for n in outputs} |
                              {("check_"+n, "检查标志") for n in outputs})
        transactions = [("exp_txn", "事务"), ("win[0]" if multicycle else "in_txn", "事务")]
        self.all_names = sorted(self.inputs + self.outputs + transactions)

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
        if not re.match(r"[\w.]", t.get("insert-1c", "insert")):
            self.hide()
            return
        self.timer = t.after(self.delay, self.refresh, t.index("insert"))

    def lookup(self):
        t = self.text
        if t.tag_ranges("sel") or t.focus_get() is not t:
            return
        line = t.get("insert linestart", "insert")
        # Existing multi-line comments have syntax tags. Check the current
        # line too, since Tab may arrive before the highlighter runs.
        if {"syn_comment", "syn_string"}.intersection(t.tag_names("insert-1c")):
            return
        block = False
        for match in _TOKEN.finditer(line):
            token = match[0]
            if block:
                block = token != "*/"
            elif token == "/*":
                block = True
            elif token == "//" or (token.startswith('"') and (len(token)==1 or not token.endswith('"'))):
                return
        if block:
            return
        member = _MEMBER.search(line)
        if member:
            names = self.outputs if member[1] == "exp_txn" else self.inputs
            prefix = member[2]
        else:
            word = re.search(r"\b[a-zA-Z_]\w*$", line)
            if not word or line[:word.start()].rstrip().endswith((".", "$", "`")):
                return
            names, prefix = self.all_names, word[0]
        start = bisect_left(names, (prefix,))
        stop = bisect_left(names, (prefix+"\U0010ffff",))
        if start < stop and names[start][0] == prefix:
            start += 1
        if start == stop:
            return
        return t.index(f"insert-{len(prefix)}c"), prefix, names[start:stop]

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
            self.menu = ActionMenu(t, x, y, "RM 补全   ·   Tab", items, dark=self.dark.get(), code=True)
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
        suffix = re.match(r"\w*", t.get("insert", "insert lineend"))[0]
        t.edit_separator()
        t.replace("insert", f"insert+{len(suffix)}c", name[len(prefix):])
        self.accepted = t.index("insert")
        t.edit_separator()
        t.see("insert")
        return "break"
