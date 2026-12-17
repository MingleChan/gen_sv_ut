"""Shared positioning and presentation for workbench dialogs."""
import tkinter as tk
from tkinter import ttk

from .theme import PAL


def place_dialog(win, owner, *, width=None, height=None, modal=False):
    """Compute geometry before mapping, using the invoking window as the anchor."""
    parent = owner.winfo_toplevel()
    if modal and parent.winfo_viewable():
        win.transient(parent)
    win.update_idletasks()
    sw, sh = win.winfo_screenwidth(), win.winfo_screenheight()
    w = min(width or win.winfo_reqwidth(), sw-40)
    h = min(height or win.winfo_reqheight(), sh-90)
    cx, cy = sw//2, sh//2
    if parent.winfo_viewable():
        cx = parent.winfo_rootx() + parent.winfo_width()//2
        cy = parent.winfo_rooty() + parent.winfo_height()//2
    x = max(8, min(cx-w//2, sw-w-16))
    y = max(32, min(cy-h//2, sh-h-48))
    win.geometry(f"{w}x{h}+{x}+{y}")
    win.deiconify()
    if modal:
        win.grab_set()
        win.bind("<Escape>", lambda _: win.destroy())


def dialog_body(win, title, subtitle, apply, label="应用"):
    win.withdraw()
    win.title(title)
    win.configure(bg=PAL["bg"])
    head = ttk.Frame(win, style="Head.TFrame", padding=(14, 10))
    head.pack(fill="x")
    ttk.Label(head, text=title, style="HeadTitle.TLabel").pack(side="left")
    ttk.Label(head, text=subtitle, width=1, anchor="e", style="Tip.TLabel").pack(
        side="right", fill="x", expand=True)
    foot = ttk.Frame(win, padding=(12, 0, 12, 12))
    foot.pack(side="bottom", fill="x")
    ttk.Button(foot, text=label, command=apply, style="Primary.TButton").pack(side="right")
    ttk.Button(foot, text="取消", command=win.destroy, width=7).pack(side="right", padx=8)
    box = ttk.Frame(win, style="Card.TFrame", padding=12)
    box.pack(fill="both", expand=True, padx=12, pady=12)
    return box


def preview_box(parent, height, *, editable=False):
    frame = ttk.Frame(parent)
    frame.pack(fill="both", expand=True, pady=(5, 0))
    text = tk.Text(frame, width=55, height=height, font="TkFixedFont", wrap="char",
                   bg=PAL["card_alt"], fg=PAL["fg"], insertbackground=PAL["fg"],
                   selectbackground=PAL["primary"], selectforeground="white",
                   highlightbackground=PAL["border"], highlightcolor=PAL["primary"],
                   relief="flat", bd=0, padx=8, pady=6, undo=editable)
    scroll = ttk.Scrollbar(frame, command=text.yview)
    text.configure(yscrollcommand=scroll.set)
    scroll.pack(side="right", fill="y")
    text.pack(fill="both", expand=True)
    return text
