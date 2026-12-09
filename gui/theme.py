# -*- coding: utf-8 -*-
"""Cross-platform fonts, palette, ttk 'clam' theme styles, and Unicode symbol toggle."""

import tkinter as tk
from tkinter import font as tkfont
from tkinter import ttk
from typing import Optional

UI_FONTS = [
    "Microsoft YaHei UI", "Microsoft YaHei", "PingFang SC", "Noto Sans CJK SC", "Noto Sans SC",
    "Source Han Sans SC", "WenQuanYi Micro Hei", "WenQuanYi Zen Hei", "Droid Sans Fallback",
    "Ubuntu", "DejaVu Sans", "Segoe UI", "Arial",
]
MONO_FONTS = [
    "Consolas", "Noto Sans Mono CJK SC", "Source Han Mono SC", "WenQuanYi Zen Hei Mono",
    "DejaVu Sans Mono", "Liberation Mono", "Ubuntu Mono", "Menlo", "Courier New",
]

# 一键开关: 是否显示轻量 Unicode 装饰符号 (True: 开启显示; False: 全部切换为纯文本/ASCII)
USE_UNICODE_SYMBOLS = True


def sym(on: str, off: str = "") -> str:
    return on if USE_UNICODE_SYMBOLS else off


PAL = {
    "bg": "#F3F5F8",
    "card": "#FFFFFF",
    "card_alt": "#FAFBFD",
    "head": "#F1F5F9",
    "border": "#D5DEE9",
    "border_in": "#C5CFD9",
    "fg": "#1F2937",
    "title": "#1E3A5F",
    "muted": "#64748B",
    "primary": "#2563EB",
    "primary_h": "#1D4ED8",
    "success": "#0F766E",
    "success_h": "#115E59",
    "zebra": "#F8FAFC",
    "term_bg": "#1B212C",
    "term_fg": "#D8DEE9",
}


def setup_fonts(root: tk.Tk) -> None:
    """Pick installed fonts per platform and apply them to Tk named fonts + clam theme styles."""
    fams = {f.lower(): f for f in tkfont.families(root)}

    def pick(cands):
        for c in cands:
            if c.lower() in fams:
                return fams[c.lower()]
        return None

    ui, mono = pick(UI_FONTS), pick(MONO_FONTS)
    for name in (
        "TkDefaultFont", "TkTextFont", "TkMenuFont", "TkHeadingFont", "TkCaptionFont",
        "TkTooltipFont", "TkSmallCaptionFont", "TkIconFont",
    ):
        try:
            f = tkfont.nametofont(name)
            f.configure(size=9, **({"family": ui} if ui else {}))
        except tk.TclError:
            pass
    try:
        f = tkfont.nametofont("TkFixedFont")
        f.configure(size=9, **({"family": mono} if mono else {}))
    except tk.TclError:
        pass
    setup_style(root, ui)


def setup_style(root: tk.Tk, ui_family: Optional[str] = None) -> None:
    """Configure a clean, cross-platform light EDA theme on ttk's built-in 'clam' engine."""
    style = ttk.Style(root)
    if "clam" in style.theme_names():
        style.theme_use("clam")
    root.configure(bg=PAL["bg"])
    bold_font = (ui_family, 9, "bold") if ui_family else ("TkDefaultFont", 9, "bold")
    small_font = (ui_family, 8) if ui_family else ("TkDefaultFont", 8)

    style.configure(".", background=PAL["bg"], foreground=PAL["fg"], bordercolor=PAL["border"])
    style.configure("TFrame", background=PAL["bg"])
    style.configure("Card.TFrame", background=PAL["card"])
    style.configure("Head.TFrame", background=PAL["head"])
    style.configure("Action.TFrame", background=PAL["card_alt"])

    style.configure("TLabel", background=PAL["bg"], foreground=PAL["fg"])
    style.configure("Card.TLabel", background=PAL["card"], foreground=PAL["fg"])
    style.configure("CardTitle.TLabel", background=PAL["card"], foreground=PAL["title"], font=bold_font)
    style.configure("CardMuted.TLabel", background=PAL["card"], foreground=PAL["muted"], font=small_font)
    style.configure("ColHead.TLabel", background=PAL["card"], foreground=PAL["muted"], font=bold_font)
    style.configure("HeadTitle.TLabel", background=PAL["head"], foreground="#334155", font=bold_font)
    style.configure("Action.TLabel", background=PAL["card_alt"], foreground=PAL["fg"])
    style.configure("ActionTitle.TLabel", background=PAL["card_alt"], foreground=PAL["title"], font=bold_font)
    style.configure("Badge.TLabel", background="#E8F0FE", foreground=PAL["title"], font=bold_font, padding=(6, 1))
    style.configure("Tip.TLabel", background=PAL["head"], foreground="#475569", padding=(8, 4))

    style.configure(
        "TButton", background="#FFFFFF", foreground=PAL["fg"], bordercolor=PAL["border_in"],
        lightcolor="#FFFFFF", darkcolor="#FFFFFF", relief="solid", borderwidth=1, padding=(8, 3),
    )
    style.map(
        "TButton",
        background=[("active", "#EEF2F7"), ("pressed", "#E2E8F0"), ("disabled", "#F1F5F9")],
        foreground=[("disabled", "#94A3B8")],
        bordercolor=[("active", "#94A3B8")],
    )

    style.configure(
        "Primary.TButton", background=PAL["primary"], foreground="#FFFFFF",
        bordercolor=PAL["primary_h"], lightcolor=PAL["primary"], darkcolor=PAL["primary_h"],
        font=bold_font, relief="solid", borderwidth=1, padding=(11, 4),
    )
    style.map(
        "Primary.TButton",
        background=[("active", PAL["primary_h"]), ("pressed", "#1E40AF"), ("disabled", "#93C5FD")],
        foreground=[("disabled", "#EFF6FF")],
    )

    style.configure(
        "Success.TButton", background=PAL["success"], foreground="#FFFFFF",
        bordercolor=PAL["success_h"], lightcolor=PAL["success"], darkcolor=PAL["success_h"],
        font=bold_font, relief="solid", borderwidth=1, padding=(11, 4),
    )
    style.map(
        "Success.TButton",
        background=[("active", PAL["success_h"]), ("pressed", "#134E4A"), ("disabled", "#99F6E4")],
        foreground=[("disabled", "#F0FDFA")],
    )

    style.configure(
        "Add.TButton", background="#EFF6FF", foreground="#1D4ED8", bordercolor="#93C5FD",
        lightcolor="#EFF6FF", darkcolor="#EFF6FF", font=bold_font, relief="solid",
        borderwidth=1, padding=(4, 0),
    )
    style.map("Add.TButton", background=[("active", "#DBEAFE"), ("pressed", "#BFDBFE")])

    style.configure(
        "Del.TButton", background="#FFFFFF", foreground="#64748B", bordercolor="#D1D5DB",
        lightcolor="#FFFFFF", darkcolor="#FFFFFF", font=bold_font, relief="solid",
        borderwidth=1, padding=(4, 0),
    )
    style.map(
        "Del.TButton",
        background=[("active", "#FEF2F2"), ("pressed", "#FEE2E2")],
        foreground=[("active", "#DC2626"), ("pressed", "#B91C1C")],
        bordercolor=[("active", "#FCA5A5")],
    )

    style.configure(
        "Accent.TButton", background="#EFF6FF", foreground="#1D4ED8", bordercolor="#93C5FD",
        lightcolor="#EFF6FF", darkcolor="#EFF6FF", relief="solid", borderwidth=1, padding=(6, 2),
    )
    style.map(
        "Accent.TButton",
        background=[("active", "#DBEAFE"), ("disabled", "#F1F5F9")],
        foreground=[("disabled", "#94A3B8")],
    )

    style.configure(
        "Link.TButton", background=PAL["head"], foreground=PAL["muted"], borderwidth=0,
        relief="flat", padding=(5, 1), font=small_font,
    )
    style.map("Link.TButton", background=[("active", "#E2E8F0")], foreground=[("active", PAL["fg"])])

    style.configure("Head.TCheckbutton", background=PAL["head"], foreground=PAL["muted"], font=small_font)
    style.map("Head.TCheckbutton", background=[("active", PAL["head"])])

    style.configure(
        "TEntry", fieldbackground="#FFFFFF", foreground=PAL["fg"],
        bordercolor=PAL["border_in"], lightcolor="#FFFFFF", darkcolor="#FFFFFF", padding=(5, 3),
    )
    style.map(
        "TEntry",
        bordercolor=[("focus", PAL["primary"]), ("disabled", "#E2E8F0")],
        fieldbackground=[("readonly", "#F8FAFC"), ("disabled", "#F1F5F9")],
        foreground=[("disabled", "#94A3B8")],
    )

    style.configure(
        "Mod.TEntry", fieldbackground="#F8FAFC", foreground=PAL["title"],
        bordercolor=PAL["border"], font=bold_font, padding=(5, 3),
    )
    style.map("Mod.TEntry", fieldbackground=[("readonly", "#F8FAFC")])

    style.configure(
        "TCombobox", fieldbackground="#FFFFFF", background="#F1F5F9", foreground=PAL["fg"],
        bordercolor=PAL["border_in"], arrowcolor="#475569", padding=(4, 3),
    )
    style.map(
        "TCombobox",
        fieldbackground=[("readonly", "#FFFFFF"), ("disabled", "#F1F5F9")],
        bordercolor=[("focus", PAL["primary"])],
    )

    style.configure(
        "TScrollbar", background="#CBD5E1", troughcolor="#F1F5F9",
        bordercolor="#E2E8F0", arrowcolor="#475569", relief="flat",
    )
    style.map("TScrollbar", background=[("active", "#94A3B8")])
    style.configure("TPanedwindow", background=PAL["bg"])
    style.configure("Sash", sashthickness=6, gripcount=0, background=PAL["bg"])


def make_card(parent, bg: str = PAL["card"]) -> tk.Frame:
    """Flat 1px-bordered card container (works consistently on Windows and Linux)."""
    return tk.Frame(parent, bg=bg, highlightbackground=PAL["border"], highlightthickness=1, bd=0)
