# -*- coding: utf-8 -*-
"""Lightweight stdlib-only syntax highlighter for tkinter.Text (SystemVerilog, Makefile, Filelist)."""

from bisect import bisect_right
import re
import tkinter as tk
from typing import Dict, List, Optional, Pattern, Tuple

# Light palette harmonious with PAL["card"] (#FFFFFF) & PAL["fg"] (#1F2937).
# Foreground colors only (never change font family/weight) so CentOS 7 CJK fonts stay intact.
SYNTAX_COLORS: Dict[str, str] = {
    "comment": "#6A737D",  # 注释
    "string": "#A16207",   # 字符串
    "keyword": "#7C3AED",  # 关键字 / 指令
    "type": "#0D9488",     # 类型名（内置类型 & 用户自定义类型）
    "func": "#B91C1C",     # 函数 / 方法名
    "var": "#1D4ED8",      # 变量名 / 环境变量
    "field": "#0284C7",    # 结构体 / 类成员 (.field)
    "number": "#EA580C",   # 数字 / SV 字面量
    "macro": "#C026D3",    # 宏 / 系统函数 / 编译开关 / Make 内置函数
    "target": "#BE123C",   # Makefile 目标
    "path": "#15803D",     # Filelist 源文件路径
}

LANG_LABELS: Dict[str, str] = {
    "sv": "SystemVerilog",
    "makefile": "Makefile",
    "filelist": "Filelist",
}

_SV_KEYWORDS = (
    "virtual|function|endfunction|task|endtask|class|endclass|extends|implements|"
    "import|export|package|endpackage|module|endmodule|interface|endinterface|"
    "program|endprogram|return|if|else|for|foreach|while|do|repeat|forever|"
    "break|continue|case|casex|casez|endcase|default|unique|priority|begin|end|"
    "input|output|inout|ref|const|local|protected|static|automatic|extern|pure|"
    "typedef|struct|enum|union|packed|parameter|localparam|super|this|null|new|"
    "inside|dist|with|rand|randc|constraint|assert|assume|cover|property|"
    "endproperty|sequence|endsequence|disable|iff|assign|always|always_ff|"
    "always_comb|always_latch|initial|final|fork|join|join_any|join_none|"
    "generate|endgenerate|genvar|posedge|negedge|wait"
)

_SV_TYPES = (
    "void|bit|logic|reg|wire|tri|byte|shortint|int|longint|integer|time|"
    "shortreal|real|realtime|string|signed|unsigned|chandle|event|dut_txn"
)

_SV_USER_TYPE_SUFFIX = r"\b[A-Za-z_]\w*(?:_t|_e|_s|_pkg)\b"
# 上下文识别自定义类型名: `MyType var_name` / `MyType [7:0] var_name` / `MyType #(P) var_name` / `pkg::`
_SV_CTX_TYPE = (
    rf"(?<!\.)\b[A-Za-z_]\w*(?="
    rf"[ \t]*::"
    rf"|[ \t]*#[ \t]*\("
    rf"|[ \t]+(?:\[[^\]\n]+\][ \t]+)*(?!\b(?:{_SV_KEYWORDS})\b)[A-Za-z_]\w*\b"
    rf")"
)

_SV_PATTERN = re.compile(
    rf"(?P<comment>//[^\n]*|/\*[\s\S]*?(?:\*/|\Z))"
    rf'|(?P<string>"(?:\\.|[^"\\\n])*")'
    rf"|(?P<macro>`[A-Za-z_]\w*|\$[A-Za-z_]\w*)"
    rf"|(?P<number>\b\d*'[sS]?[bBoOdDhH][0-9a-fA-F_xXzZ?]+|'[01xXzZ]\b|\b\d[\d_]*(?:\.[\d_]+)?\b)"
    rf"|(?P<decl_type>\b(?:class|extends|interface|package)\s+[A-Za-z_]\w*\b)"
    rf"|(?P<keyword>\b(?:{_SV_KEYWORDS})\b)"
    rf"|(?P<type>\b(?:{_SV_TYPES})\b|{_SV_USER_TYPE_SUFFIX}|{_SV_CTX_TYPE})"
    rf"|(?P<func>\b[A-Za-z_]\w*(?=\s*\())"
    rf"|(?P<field>(?<=\.)[A-Za-z_]\w*\b)"
    rf"|(?P<var>\b[A-Za-z_]\w*\b)"
)

_MAKE_DIRECTIVES = (
    r"\.(?:PHONY|DEFAULT_GOAL|SILENT|SUFFIXES|PRECIOUS|SECONDARY|DELETE_ON_ERROR)\b|"
    r"(?:^|(?<=\s))(?:ifeq|ifneq|ifdef|ifndef|else|endif|-?include|sinclude|"
    r"export|unexport|override|define|endef|undefine|private|vpath)\b"
)

_MAKE_FUNCS = (
    "shell|strip|notdir|dir|firstword|lastword|addprefix|addsuffix|patsubst|"
    "subst|filter|filter-out|wildcard|foreach|if|or|and|call|eval|value|"
    "origin|flavor|info|warning|error|abspath|realpath|sort|word|words|"
    "wordlist|findstring|basename|suffix|join"
)

_MAKE_SHELL_KW = (
    "if|then|elif|else|fi|for|in|do|done|while|case|esac|exit|echo|printf|set"
)

_MAKE_PATTERN = re.compile(
    rf"(?P<comment>#[^\n]*)"
    rf'|(?P<string>"(?:\\.|[^"\\\n])*"|\'(?:[^\'\\\n]|\\.)*\')'
    rf"|(?P<var>^[ \t]*(?:export\s+|override\s+)?[A-Za-z_][A-Za-z0-9_]*(?=\s*(?:::?=|\?=|\+=|=))"
    rf"|\$\([A-Za-z0-9_.-]+\)|\$\{{[A-Za-z0-9_.-]+\}}|\$\$[\w@<?^*]+|\$[@<?^*+%])"
    rf"|(?P<keyword>{_MAKE_DIRECTIVES})"
    rf"|(?P<target>^[A-Za-z0-9_./%-]+(?=\s*:(?!=)))"
    rf"|(?P<macro>(?<=\$\()(?:{_MAKE_FUNCS})\b)"
    rf"|(?P<type>(?<=[\t ;@])(?:{_MAKE_SHELL_KW})\b)",
    re.MULTILINE,
)

_FILELIST_PATTERN = re.compile(
    r"(?P<comment>//[^\n]*|/\*[\s\S]*?\*/|#[^\n]*)"
    r'|(?P<string>"(?:\\.|[^"\\\n])*")'
    r"|(?P<var>\$\([A-Za-z0-9_.-]+\)|\$\{[A-Za-z0-9_.-]+\}|\$[A-Za-z_]\w*)"
    r"|(?P<macro>(?:^|(?<=\s))(?:\+[A-Za-z_][\w+.-]*(?:=[^\s]*)?|-[A-Za-z_][\w-]*))"
    r"|(?P<path>[^\s\"']+?\.(?:sv|svh|v|vh|vp|svp|f|fl|inc|c|cc|cpp|h|hpp)\b)"
)

_PATTERNS: Dict[str, Pattern[str]] = {
    "sv": _SV_PATTERN,
    "makefile": _MAKE_PATTERN,
    "filelist": _FILELIST_PATTERN,
}


def detect_lang(rel_path: str) -> str:
    """Infer syntax highlighting language from a relative file path."""
    low = rel_path.replace("\\", "/").rsplit("/", 1)[-1].lower()
    if low == "makefile" or low.endswith(".mk"):
        return "makefile"
    if low.endswith((".f", ".fl")):
        return "filelist"
    if low.endswith((".sv", ".svh", ".v", ".vh")):
        return "sv"
    return ""


class SyntaxHighlighter:
    """Debounced regex highlighter attached to a tk.Text widget."""

    def __init__(self, text_widget: tk.Text, lang: str):
        self.text = text_widget
        self.lang = lang
        self.pattern = _PATTERNS.get(lang)
        self._after_id: Optional[str] = None
        if self.pattern is None:
            return
        for tag, fg in SYNTAX_COLORS.items():
            self.text.tag_configure(f"syn_{tag}", foreground=fg)
        self.text.tag_raise("sel")
        self.text.bind("<<Modified>>", self._on_modified, add="+")
        self.text.bind("<Destroy>", self._on_destroy, add="+")
        self.highlight()

    def _on_modified(self, _event=None):
        if self.text.edit_modified():
            self.text.edit_modified(False)
            self._schedule()

    def _on_destroy(self, _event=None):
        if self._after_id is not None:
            try:
                self.text.after_cancel(self._after_id)
            except tk.TclError:
                pass
            self._after_id = None

    def _schedule(self):
        if self._after_id is not None:
            try:
                self.text.after_cancel(self._after_id)
            except tk.TclError:
                pass
        self._after_id = self.text.after(60, self.highlight)

    def highlight(self):
        self._after_id = None
        if self.pattern is None or not self.text.winfo_exists():
            return
        content = self.text.get("1.0", "end-1c")
        for tag in SYNTAX_COLORS:
            self.text.tag_remove(f"syn_{tag}", "1.0", "end")
        if not content:
            return

        line_starts: List[int] = [0]
        pos = content.find("\n")
        while pos != -1:
            line_starts.append(pos + 1)
            pos = content.find("\n", pos + 1)

        def to_idx(offset: int) -> str:
            line_idx = bisect_right(line_starts, offset) - 1
            return f"{line_idx + 1}.{offset - line_starts[line_idx]}"

        buckets: Dict[str, List[str]] = {}
        for m in self.pattern.finditer(content):
            kind = m.lastgroup
            if not kind:
                continue
            start, end = m.span()
            if kind == "decl_type":
                seg = content[start:end]
                kw_m = re.match(r"([A-Za-z_]+)(\s+)", seg)
                if kw_m:
                    buckets.setdefault("syn_keyword", []).extend((to_idx(start), to_idx(start + len(kw_m.group(1)))))
                    buckets.setdefault("syn_type", []).extend((to_idx(start + kw_m.end()), to_idx(end)))
                    continue
            if kind == "var" and self.lang == "makefile":
                # Keep `export` / `override` prefix colored as keyword instead of var.
                seg = content[start:end]
                kw_m = re.match(r"([ \t]*)(export|override)(\s+)", seg)
                if kw_m:
                    kw_start = start + len(kw_m.group(1))
                    kw_end = kw_start + len(kw_m.group(2))
                    buckets.setdefault("syn_keyword", []).extend((to_idx(kw_start), to_idx(kw_end)))
                    start = start + kw_m.end()
            buckets.setdefault(f"syn_{kind}", []).extend((to_idx(start), to_idx(end)))

        for tag_name, ranges in buckets.items():
            self.text.tag_add(tag_name, *ranges)
        self.text.tag_raise("sel")
