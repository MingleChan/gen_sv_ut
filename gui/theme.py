# -*- coding: utf-8 -*-
"""Cross-platform fonts, palette, ttk 'clam' theme styles, and Unicode symbol toggle."""

import shutil
import subprocess
import sys
import tkinter as tk
from tkinter import font as tkfont
from tkinter import ttk
from typing import Dict, Optional, Sequence, Tuple

# 按优先级分组的 CJK 候选字体（组间有序，不含无中文的纯拉丁字体）
UI_FONTS = [
    # 1. Windows
    "Microsoft YaHei UI", "Microsoft YaHei", "SimHei", "NSimSun",
    # 2. Linux fontconfig
    "Noto Sans CJK SC", "Noto Sans SC", "Source Han Sans SC",
    "WenQuanYi Micro Hei", "WenQuanYi Zen Hei", "Droid Sans Fallback",
    "AR PL UMing CN", "AR PL UMing", "AR PL UKai CN", "AR PL UKai", "UKai CN",
    # 3. X11 核心字体（无 Xft 的 CentOS 7 Tk 8.6 实际可用）
    "AR PL ShanHeiSun Uni", "ShanHeiSun", "UMing", "UKai",
    "Song", "Kai", "FangSong", "Ming", "Sun",
    # 4. macOS
    "PingFang SC", "Hiragino Sans GB", "STHeiti", "Arial Unicode MS",
]
MONO_FONTS = [
    *(["Consolas"] if sys.platform == "win32" else []),
    "Noto Sans Mono CJK SC", "Source Han Mono SC", "WenQuanYi Zen Hei Mono",
    "Sarasa Mono SC", "NSimSun",
    *(["Menlo"] if sys.platform == "darwin" else []),
]

_NAMED_FONTS = (
    "TkDefaultFont", "TkTextFont", "TkHeadingFont", "TkCaptionFont",
    "TkMenuFont", "TkTooltipFont", "TkIconFont", "TkSmallCaptionFont",
)
_TTK_BASE_STYLES = (
    ".", "TLabel", "TButton", "TLabelframe", "TLabelframe.Label",
    "TEntry", "TCombobox", "TCheckbutton",
)
_TTK_CUSTOM_BASE_STYLES = ("Card.TLabel", "Action.TLabel", "Tip.TLabel", "Accent.TButton")
_TTK_BOLD_STYLES = (
    "CardTitle.TLabel", "ColHead.TLabel", "HeadTitle.TLabel", "ActionTitle.TLabel",
    "Badge.TLabel", "Primary.TButton", "Success.TButton", "Add.TButton",
    "Del.TButton", "Mod.TEntry",
)
_TTK_SMALL_STYLES = ("CardMuted.TLabel", "Link.TButton", "Head.TCheckbutton")

# 一键开关: 是否显示轻量 Unicode 装饰符号 (True: 开启显示; False: 全部切换为纯文本/ASCII)
# 默认关闭，避免 CentOS 7 等旧版 Linux / 无 Xft 字体缺字形显示为豆腐块
USE_UNICODE_SYMBOLS = False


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
    "zebra": "#EFF4FA",
    "new_row": "#C1F4DF",
    "term_bg": "#1B212C",
    "term_fg": "#D8DEE9",
}


def _norm_family(name: str) -> str:
    return "".join(name.lower().split())


def _build_family_map(families: Sequence[str]) -> Dict[str, str]:
    norm_map: Dict[str, str] = {}
    for fam in families:
        key = _norm_family(fam)
        if key and key not in norm_map:
            norm_map[key] = fam
    return norm_map


def _pick_cjk_family(families: Sequence[str], candidates: Sequence[str]) -> Optional[str]:
    """Match candidate fonts against Tk families: normalized exact match first, then prefix match."""
    norm_map = _build_family_map(families)
    for cand in candidates:
        key = _norm_family(cand)
        if key in norm_map:
            return norm_map[key]
    for cand in candidates:
        key = _norm_family(cand)
        if not key:
            continue
        for fam_key, fam in norm_map.items():
            if fam_key.startswith(key):
                return fam
    return None


def _pick_fc_cjk_family(norm_map: Dict[str, str]) -> Optional[str]:
    """Channel B: query fc-list :lang=zh and accept only families also known to Tk."""
    if not shutil.which("fc-list"):
        return None
    try:
        res = subprocess.run(
            ["fc-list", ":lang=zh", "family"],
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
            universal_newlines=True, encoding="utf-8", errors="replace", timeout=5,
        )
    except (OSError, subprocess.SubprocessError):
        return None
    if res.returncode != 0:
        return None
    for line in res.stdout.splitlines():
        for part in line.split(","):
            key = _norm_family(part)
            if key and key in norm_map:
                return norm_map[key]
    return None


def _smaller_size(size: int) -> int:
    if size > 0:
        return max(size - 1, 7)
    if size < 0:
        return min(size + 1, -10)
    return 8


def _configure_verified_font(
    f: tkfont.Font,
    family: str,
    size: int,
    weight: str,
    slant: str,
    fallback_size: int,
    strict_family: bool,
) -> tkfont.Font:
    kw = {"size": size, "weight": weight, "slant": slant}
    if family:
        kw["family"] = family
    f.configure(**kw)
    if strict_family and family and _norm_family(f.actual("family")) != _norm_family(family):
        if weight != "normal":
            f.configure(weight="normal")
        if _norm_family(f.actual("family")) != _norm_family(family) and size != fallback_size:
            f.configure(size=fallback_size)
    return f


def _resolve_base_spec(root: tk.Tk, ui_family: Optional[str]) -> Tuple[str, int, str, str, bool]:
    saved = getattr(root, "_cjk_spec", None)
    if saved is not None and (ui_family is None or _norm_family(saved[0]) == _norm_family(ui_family)):
        return saved
    default_font = tkfont.nametofont("TkDefaultFont")
    actual = default_font.actual()
    eff_family = ui_family or actual.get("family") or ""
    eff_size = int(actual.get("size") or 9)
    eff_weight = actual.get("weight") or "normal"
    eff_slant = actual.get("slant") or "roman"
    return eff_family, eff_size, eff_weight, eff_slant, bool(ui_family)


def _ensure_font_set(root: tk.Tk, ui_family: Optional[str] = None) -> Dict[str, tkfont.Font]:
    """Create or update root-retained tkfont.Font objects (retained on root to avoid GC)."""
    eff_family, eff_size, eff_weight, eff_slant, strict_cjk = _resolve_base_spec(root, ui_family)
    small_size = _smaller_size(eff_size)
    specs = {
        "base": (eff_size, eff_weight),
        "bold": (eff_size, "bold"),
        "small": (small_size, eff_weight),
        "badge": (small_size, "bold"),
    }
    fonts: Dict[str, tkfont.Font] = getattr(root, "_cjk_fonts", None) or {}
    for key, (sz, wt) in specs.items():
        f = fonts.get(key)
        if f is None:
            f = tkfont.Font(root=root)
            fonts[key] = f
        _configure_verified_font(
            f, eff_family, sz, wt, eff_slant,
            fallback_size=eff_size, strict_family=strict_cjk,
        )
    # 挂到 root 保引用，避免 tkfont.Font 被 GC 删除底层 Tcl 字体导致 ttk.Style 悬空
    root._cjk_fonts = fonts
    root._cjk_style_font = fonts["base"]
    return fonts


def get_font(widget: tk.Misc, kind: str = "base"):
    """Return a root-retained tkfont.Font by role ('base'|'bold'|'small'|'badge')."""
    root = widget._root()
    fonts = getattr(root, "_cjk_fonts", None)
    if fonts and kind in fonts:
        return fonts[kind]
    return "TkDefaultFont"


def _apply_style_fonts(root: tk.Tk, style: ttk.Style, fonts: Dict[str, tkfont.Font]) -> None:
    root.option_add("*Font", fonts["base"])
    for cls in _TTK_BASE_STYLES + _TTK_CUSTOM_BASE_STYLES:
        style.configure(cls, font=fonts["base"])
    for cls in _TTK_BOLD_STYLES:
        style.configure(cls, font=fonts["bold"])
    for cls in _TTK_SMALL_STYLES:
        style.configure(cls, font=fonts["small"])


def setup_fonts(root: tk.Tk) -> Optional[str]:
    """Pick installed CJK fonts via 3 channels and apply to Tk named fonts + clam theme styles."""
    families = tkfont.families(root)
    norm_map = _build_family_map(families)

    # 通道 A: 从 Tk families 匹配（含 X11 核心字体，归一化精确 -> 前缀匹配）
    ui = _pick_cjk_family(families, UI_FONTS)
    # 通道 B: fc-list :lang=zh 兜底（仅接受同时存在于 Tk families 中的族）
    if ui is None:
        ui = _pick_fc_cjk_family(norm_map)

    default_font = tkfont.nametofont("TkDefaultFont")
    try:
        default_font.configure(size=9, **({"family": ui} if ui else {}))
    except tk.TclError:
        pass
    actual = default_font.actual()
    eff_family = actual.get("family") or ui or ""
    eff_size = int(actual.get("size") or 9)
    eff_weight = actual.get("weight") or "normal"
    eff_slant = actual.get("slant") or "roman"
    strict_cjk = bool(ui and eff_family)

    named_kw = {"size": eff_size, "weight": eff_weight, "slant": eff_slant}
    if eff_family:
        named_kw["family"] = eff_family
    for name in _NAMED_FONTS:
        try:
            tkfont.nametofont(name).configure(**named_kw)
        except tk.TclError:
            pass

    mono = _pick_cjk_family(families, MONO_FONTS)
    try:
        fixed = tkfont.nametofont("TkFixedFont")
        if mono:
            fixed.configure(family=mono, size=9)
        elif ui and eff_family:
            fixed.configure(family=eff_family, size=eff_size)
        else:
            fixed.configure(size=9)
    except tk.TclError:
        pass

    root._cjk_family = eff_family if ui else None
    root._cjk_spec = (eff_family, eff_size, eff_weight, eff_slant, strict_cjk)
    setup_style(root, eff_family if ui else None)
    return root._cjk_family


def reinforce_style_fonts(root: tk.Tk, ui_family: Optional[str] = None) -> None:
    """Re-apply ttk.Style fonts after UI creation and keep Font references pinned on root."""
    fam = ui_family if ui_family is not None else getattr(root, "_cjk_family", None)
    fonts = _ensure_font_set(root, fam)
    style = ttk.Style(root)
    _apply_style_fonts(root, style, fonts)


def setup_style(root: tk.Tk, ui_family: Optional[str] = None) -> None:
    """Configure a clean, cross-platform light EDA theme on ttk's built-in 'clam' engine."""
    style = ttk.Style(root)
    if "clam" in style.theme_names():
        style.theme_use("clam")
    root.configure(bg=PAL["bg"])
    fonts = _ensure_font_set(root, ui_family)
    base_font = fonts["base"]
    bold_font = fonts["bold"]
    small_font = fonts["small"]

    # 通道 C: 全局默认字体 + ttk.Style 逐类配置（Font 对象挂 root 保引用）
    root.option_add("*Font", base_font)
    style.configure(".", background=PAL["bg"], foreground=PAL["fg"], bordercolor=PAL["border"], font=base_font)
    style.configure("TNotebook.Tab", padding=(18,7), font=bold_font)
    style.map("TNotebook.Tab",background=[("selected", PAL["primary"])],
              foreground=[("selected", "white")])
    style.configure("Treeview",rowheight=base_font.metrics("linespace")+10,
                    fieldbackground=PAL["card"],background=PAL["card"])
    style.configure("Treeview.Heading", padding=(5,5), font=bold_font)
    style.map("Treeview",background=[("selected",PAL["primary"])],foreground=[("selected","white")])
    style.configure("TFrame", background=PAL["bg"])
    style.configure("Card.TFrame", background=PAL["card"])
    style.configure("Head.TFrame", background=PAL["head"])
    style.configure("Action.TFrame", background=PAL["card_alt"])
    style.configure("TLabelframe", background=PAL["bg"], font=base_font)
    style.configure("TLabelframe.Label", background=PAL["bg"], foreground=PAL["fg"], font=base_font)

    style.configure("TLabel", background=PAL["bg"], foreground=PAL["fg"], font=base_font)
    style.configure("Card.TLabel", background=PAL["card"], foreground=PAL["fg"], font=base_font)
    style.configure("CardTitle.TLabel", background=PAL["card"], foreground=PAL["title"], font=bold_font)
    style.configure("CardMuted.TLabel", background=PAL["card"], foreground=PAL["muted"], font=small_font)
    style.configure("ColHead.TLabel", background=PAL["card"], foreground=PAL["muted"], font=bold_font)
    style.configure("HeadTitle.TLabel", background=PAL["head"], foreground="#334155", font=bold_font)
    style.configure("Action.TLabel", background=PAL["card_alt"], foreground=PAL["fg"], font=base_font)
    style.configure("ActionTitle.TLabel", background=PAL["card_alt"], foreground=PAL["title"], font=bold_font)
    style.configure("Badge.TLabel", background="#E8F0FE", foreground=PAL["title"], font=bold_font, padding=(6, 1))
    style.configure("Tip.TLabel", background=PAL["head"], foreground="#475569", padding=(8, 4), font=base_font)

    style.configure(
        "TButton", background="#FFFFFF", foreground=PAL["fg"], bordercolor=PAL["border_in"],
        lightcolor="#FFFFFF", darkcolor="#FFFFFF", relief="solid", borderwidth=1, padding=(8, 3),
        font=base_font,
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
        font=base_font,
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

    style.configure("TCheckbutton", background=PAL["bg"], foreground=PAL["fg"], font=base_font)
    style.configure("Head.TCheckbutton", background=PAL["head"], foreground=PAL["muted"], font=small_font)
    style.map("Head.TCheckbutton", background=[("active", PAL["head"])])

    style.configure(
        "TEntry", fieldbackground="#FFFFFF", foreground=PAL["fg"],
        bordercolor=PAL["border_in"], lightcolor="#FFFFFF", darkcolor="#FFFFFF", padding=(5, 3),
        font=base_font,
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
        bordercolor=PAL["border_in"], arrowcolor="#475569", padding=(4, 3), font=base_font,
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
