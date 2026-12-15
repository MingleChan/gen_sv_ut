#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
gen_sv_ut.py - Pure SystemVerilog (Non-UVM) Unit Test Environment Generator

Fused Engineering Edition:
  - Python 3.8+ standard library ONLY (zero third-party dependencies).
  - Mini Verilog/SV preprocessor (`include, `define, `ifdef/`elsif/`else/`endif)
    with -I / -D CLI support.
  - Robust ANSI & non-ANSI RTL parser (parameters/localparams, sticky ports,
    double qualifiers, signed, packed & multi-dim unpacked arrays, inout).
  - Hierarchical `.tpl` template engine supporting `@@VAR_NAME@@` placeholders
    plus lightweight `@@FOR`/`@@IF`/`@@IFNOT` directives with strict post-render
    residual validation.
  - Generates IEEE 1800-2017 compliant pure-SV UT with 0ns `ut_enabled + ut_epoch`
    async-reset hardware gating, race-free clocking blocks, closed-loop
    driving, 3 RM templates, 3 extended stimulus classes, per-field
    scoreboard check masks, and zero-case self-registering test manager.
"""

from __future__ import annotations

import argparse
from core import flow
import datetime
import os
import pathlib
import re
import sys
from dataclasses import dataclass, field
from typing import Any, Dict, List, Optional, Tuple


# ==============================================================================
# Data Structures
# ==============================================================================

@dataclass
class ParamInfo:
    """Represents a parsed Verilog/SystemVerilog parameter or localparam."""
    name: str
    param_kind: str          # "parameter" or "localparam"
    data_type: str           # e.g., "int", "logic [7:0]", or ""
    default_val: str         # e.g., "32", "(1 << ADDR_W)"

    @property
    def is_local(self) -> bool:
        return self.param_kind == "localparam"

    def decl_str(self, with_semicolon: bool = True) -> str:
        type_part = f" {self.data_type}" if self.data_type else ""
        semi = ";" if with_semicolon else ""
        return f"{self.param_kind}{type_part} {self.name} = {self.default_val}{semi}"


SCALAR_BASE_TYPES = {"", "logic", "wire", "reg", "bit", "tri", "wand", "wor"}
BUILTIN_INT_TYPES = {"byte", "shortint", "int", "longint", "integer", "time"}


@dataclass
class PortInfo:
    """Represents a parsed Verilog/SystemVerilog module port."""
    name: str
    direction: str           # "input", "output", "inout"
    data_type: str           # "logic", "wire", "reg", "bit", or custom typedef
    is_signed: bool = False
    packed_dim: str = ""     # e.g., "[DATA_W-1:0]" or "[3:0][7:0]"
    unpacked_dim: str = ""   # e.g., "[0:3]" or "[0:3][0:1]"

    @property
    def is_custom_type(self) -> bool:
        return self.data_type.strip() not in (SCALAR_BASE_TYPES | BUILTIN_INT_TYPES)

    @property
    def is_scalar(self) -> bool:
        if self.unpacked_dim or self.data_type.strip() not in SCALAR_BASE_TYPES:
            return False
        dim = self.packed_dim.replace(" ", "")
        return dim in ("", "[0:0]")

    @property
    def has_unpacked(self) -> bool:
        return bool(self.unpacked_dim.strip())

    @property
    def unpacked_dim_list(self) -> List[str]:
        if not self.unpacked_dim.strip():
            return []
        dims: List[str] = []
        depth = 0
        start = -1
        for i, ch in enumerate(self.unpacked_dim):
            if ch == "[":
                if depth == 0:
                    start = i
                depth += 1
            elif ch == "]":
                depth -= 1
                if depth == 0 and start != -1:
                    dims.append(self.unpacked_dim[start : i + 1])
                    start = -1
        return dims

    def sv_var_type(self) -> str:
        """Returns a variable-compatible SV type (converts wire/reg/empty to logic)."""
        base = self.data_type.strip()
        if not base or base in ("wire", "tri", "wand", "wor", "reg"):
            base = "logic"
        sign_str = " signed" if self.is_signed else ""
        p_dim = f" {self.packed_dim}" if self.packed_dim else ""
        return f"{base}{sign_str}{p_dim}"

    def sv_net_type(self) -> str:
        """Returns a net-compatible SV type for inout tri-state wires."""
        sign_str = " signed" if self.is_signed else ""
        p_dim = f" {self.packed_dim}" if self.packed_dim else ""
        return f"wire{sign_str}{p_dim}"

    def zero_literal(self) -> str:
        ndims = len(self.unpacked_dim_list)
        if ndims == 0:
            return "'0"
        lit = "'0"
        for _ in range(ndims):
            lit = f"'{{default: {lit}}}"
        return lit

    def ones_literal(self) -> str:
        return "'{default: '1}" if self.has_unpacked else "'1"


@dataclass
class DutInfo:
    """Aggregated information extracted from the DUT top module."""
    module_name: str
    dut_file: pathlib.Path
    pkg_imports: List[str] = field(default_factory=list)
    params: List[ParamInfo] = field(default_factory=list)
    ports: List[PortInfo] = field(default_factory=list)
    clk_name: str = "tb_clk"
    has_clk_port: bool = False
    rst_name: str = "tb_rst_n"
    has_rst_port: bool = False
    rst_pol: str = "low"     # "low" or "high"
    # Build metadata
    include_dirs: List[pathlib.Path] = field(default_factory=list)
    defines: List[str] = field(default_factory=list)
    flow: dict = field(default_factory=dict)


# ==============================================================================
# Mini Verilog / SystemVerilog Preprocessor (Pure Stdlib)
# ==============================================================================

class SvPreprocessor:
    """Line-oriented preprocessor handling comments, `include, `define, and `ifdef."""

    IDENT = r"[A-Za-z_][A-Za-z_0-9$]*"
    STRING = r'"(?:\\[\s\S]|[^"\\])*"'
    ESCAPED = r"\\[^\s]+"

    COMMENTS_RE = re.compile(rf"{STRING}|{ESCAPED}|//[^\n\r]*|/\*[\s\S]*?(?:\*/|\Z)")
    DIRECTIVE_RE = re.compile(rf"^\s*`({IDENT})\b(.*)$")
    MACRO_RE = re.compile(rf"{STRING}|{ESCAPED}|`({IDENT})")
    ATTR_RE = re.compile(r"\(\*[\s\S]*?\*\)")
    IGNORED_DIRECTIVES = {
        "timescale", "default_nettype", "resetall", "celldefine", "endcelldefine",
        "begin_keywords", "end_keywords", "line", "pragma",
        "unconnected_drive", "nounconnected_drive",
    }

    @classmethod
    def strip_comments(cls, text: str, src_label: str = "") -> str:
        def _repl(match: re.Match) -> str:
            tok = match.group(0)
            if not tok.startswith(("//", "/*")):
                return tok
            if tok.startswith("/*") and not tok[2:].endswith("*/"):
                line_no = text.count("\n", 0, match.start()) + 1
                raise ValueError(f"Unterminated '/*' block comment at {src_label}:{line_no}")
            return re.sub(r"[^\r\n]", " ", tok)

        return cls.COMMENTS_RE.sub(_repl, text)

    @classmethod
    def preprocess(
        cls,
        root_file: pathlib.Path,
        include_dirs: Optional[List[pathlib.Path]] = None,
        defines: Optional[List[str]] = None,
    ) -> str:
        inc_dirs = include_dirs or []
        macros: Dict[str, Optional[str]] = {}
        for d in (defines or []):
            name, eq, val = d.partition("=")
            if not re.fullmatch(cls.IDENT, name):
                raise ValueError(f"Invalid -D macro definition '{d}'; expected NAME or NAME=VALUE")
            macros[name] = val if eq else "1"

        def _expand(line: str, active: Tuple[str, ...] = ()) -> str:
            def _sub(m: re.Match) -> str:
                m_name = m.group(1)
                if m_name is None or macros.get(m_name) is None or m_name in active:
                    return m.group(0)
                return _expand(macros[m_name] or "", active + (m_name,))
            return cls.MACRO_RE.sub(_sub, line)

        def _read(file_path: pathlib.Path, depth: int) -> str:
            if depth > 64:
                raise ValueError(f"Include nesting exceeded 64 levels at '{file_path}'")
            raw = file_path.read_text(encoding="utf-8-sig", errors="ignore")
            no_cmt = cls.strip_comments(raw, str(file_path)).replace("\\\r\n", "").replace("\\\n", "")
            out_lines: List[str] = []
            # Stack of (parent_enabled, branch_taken)
            branches: List[Tuple[bool, bool]] = []
            enabled = True

            for lineno, line in enumerate(no_cmt.splitlines(), start=1):
                dm = cls.DIRECTIVE_RE.match(line)
                op, arg = (dm.group(1), dm.group(2).strip()) if dm else (None, "")

                if op in ("ifdef", "ifndef"):
                    sym = arg.split()[0] if arg else ""
                    take = (sym in macros) if op == "ifdef" else (sym not in macros)
                    branches.append((enabled, take))
                    enabled = enabled and take
                elif op in ("elsif", "else", "endif"):
                    if not branches:
                        raise ValueError(f"{file_path}:{lineno}: unexpected '`{op}' without matching `ifdef")
                    parent_en, already_taken = branches[-1]
                    if op == "endif":
                        branches.pop()
                        enabled = parent_en
                    else:
                        sym = arg.split()[0] if arg else ""
                        take = (not already_taken) and (op == "else" or sym in macros)
                        branches[-1] = (parent_en, already_taken or take)
                        enabled = parent_en and take
                elif not enabled or op in cls.IGNORED_DIRECTIVES:
                    continue
                elif op == "define":
                    dm2 = re.fullmatch(rf"({cls.IDENT})(.*)", arg)
                    if dm2:
                        m_name, m_body = dm2.groups()
                        # Ignore function-like macro expansion (keep object-like macros)
                        macros[m_name] = None if m_body.startswith("(") else m_body.strip()
                elif op == "undef":
                    sym = arg.split()[0] if arg else ""
                    macros.pop(sym, None)
                elif op == "include":
                    inc_m = re.match(r'^"([^"\n]+)"', _expand(arg))
                    if inc_m:
                        inc_name = inc_m.group(1)
                        found = None
                        for cand_dir in [file_path.parent] + list(inc_dirs):
                            cand = cand_dir / inc_name
                            if cand.is_file():
                                found = cand
                                break
                        if found is not None:
                            out_lines.append(_read(found, depth + 1))
                        else:
                            print(
                                f"[WARN] {file_path}:{lineno}: `include \"{inc_name}\" not found "
                                f"(pass -I <dir> to resolve if needed).",
                                file=sys.stderr,
                            )
                else:
                    out_lines.append(_expand(line))

            if branches:
                raise ValueError(f"{file_path}: missing `endif for conditional directive")
            return "\n".join(out_lines)

        preprocessed = _read(root_file, 0)
        return cls.ATTR_RE.sub(" ", preprocessed)


# ==============================================================================
# Verilog / SystemVerilog Top-Level Parser
# ==============================================================================

class SvRtlParser:
    """Robust standard-library parser for ANSI and non-ANSI Verilog/SV modules."""

    @staticmethod
    def extract_balanced(text: str, open_idx: int, open_ch: str = "(", close_ch: str = ")") -> Tuple[str, int]:
        """Extracts balanced content inside (...) starting at open_idx."""
        if open_idx >= len(text) or text[open_idx] != open_ch:
            raise ValueError(f"Expected '{open_ch}' at index {open_idx}")
        depth = 0
        idx = open_idx
        while idx < len(text):
            ch = text[idx]
            if ch == open_ch:
                depth += 1
            elif ch == close_ch:
                depth -= 1
                if depth == 0:
                    return text[open_idx + 1 : idx], idx + 1
            idx += 1
        raise ValueError(f"Unbalanced '{open_ch}...{close_ch}' in RTL source")

    @staticmethod
    def split_top_level(text: str, sep: str = ",") -> List[str]:
        """Splits text by `sep` while ignoring separators inside (), [], or {}."""
        items: List[str] = []
        buf: List[str] = []
        paren = 0
        brack = 0
        brace = 0
        for ch in text:
            if ch == "(":
                paren += 1
            elif ch == ")":
                paren = max(0, paren - 1)
            elif ch == "[":
                brack += 1
            elif ch == "]":
                brack = max(0, brack - 1)
            elif ch == "{":
                brace += 1
            elif ch == "}":
                brace = max(0, brace - 1)

            if ch == sep and paren == 0 and brack == 0 and brace == 0:
                piece = "".join(buf).strip()
                if piece:
                    items.append(piece)
                buf = []
            else:
                buf.append(ch)
        tail = "".join(buf).strip()
        if tail:
            items.append(tail)
        return items

    @classmethod
    def parse_file(
        cls,
        dut_file: pathlib.Path,
        top_module: str,
        clk_override: Optional[str] = None,
        rst_override: Optional[str] = None,
        rst_pol_override: Optional[str] = None,
        include_dirs: Optional[List[pathlib.Path]] = None,
        defines: Optional[List[str]] = None,
    ) -> DutInfo:
        clean_text = SvPreprocessor.preprocess(
            dut_file,
            include_dirs=include_dirs,
            defines=defines,
        )

        # Match `module <top_module> ... endmodule`
        mod_pat = re.compile(
            rf"\b(?:macro)?module\s+(?:automatic\s+|static\s+)?{re.escape(top_module)}\b",
            re.MULTILINE,
        )
        mod_match = mod_pat.search(clean_text)
        if not mod_match:
            raise RuntimeError(f"Module '{top_module}' not found in '{dut_file}'.")

        end_pat = re.compile(r"\bendmodule\b")
        end_match = end_pat.search(clean_text, mod_match.end())
        if not end_match:
            raise RuntimeError(f"Matching 'endmodule' for '{top_module}' not found in '{dut_file}'.")

        pre_module_text = cls._strip_enclosing_units(clean_text[: mod_match.start()])
        after_mod_name = clean_text[mod_match.end() : end_match.start()]

        # 1. Extract top-level and module-header package imports
        pkg_imports: List[str] = []
        import_re = re.compile(r"\bimport\s+[A-Za-z_]\w*::[^;]+;")
        for imp_m in import_re.finditer(pre_module_text):
            stmt = " ".join(imp_m.group(0).split())
            if stmt not in pkg_imports:
                pkg_imports.append(stmt)

        cursor = 0
        n_len = len(after_mod_name)
        while cursor < n_len:
            while cursor < n_len and after_mod_name[cursor].isspace():
                cursor += 1
            imp_m = re.match(r"import\s+[A-Za-z_]\w*::[^;]+;", after_mod_name[cursor:])
            if imp_m:
                stmt = " ".join(imp_m.group(0).split())
                if stmt not in pkg_imports:
                    pkg_imports.append(stmt)
                cursor += imp_m.end()
            else:
                break

        # 2. Extract optional `#(...)` parameter header
        has_hash_params = False
        header_param_str = ""
        if cursor < n_len and after_mod_name[cursor] == "#":
            has_hash_params = True
            cursor += 1
            while cursor < n_len and after_mod_name[cursor].isspace():
                cursor += 1
            if cursor < n_len and after_mod_name[cursor] == "(":
                header_param_str, cursor = cls.extract_balanced(after_mod_name, cursor, "(", ")")

        while cursor < n_len and after_mod_name[cursor].isspace():
            cursor += 1

        # 3. Extract `(...)` port header
        port_header_str = ""
        if cursor < n_len and after_mod_name[cursor] == "(":
            port_header_str, cursor = cls.extract_balanced(after_mod_name, cursor, "(", ")")

        semi_idx = after_mod_name.find(";", cursor)
        body_str = after_mod_name[semi_idx + 1 :] if semi_idx != -1 else ""

        for imp_m in import_re.finditer(body_str):
            stmt = " ".join(imp_m.group(0).split())
            if stmt not in pkg_imports:
                pkg_imports.append(stmt)

        # 4. Parse parameters and localparams (with transitive dependency closure for body localparams)
        params: List[ParamInfo] = []
        if has_hash_params and header_param_str.strip():
            params.extend(cls._parse_param_list(header_param_str, default_kind="parameter"))

        body_params = cls._parse_body_params(body_str, has_hash_params=has_hash_params)

        # 5. Parse ANSI or Non-ANSI ports
        ports = cls._parse_ports(port_header_str, body_str)

        existing_param_names = {p.name for p in params}
        # First add non-local body parameters (valid when module has no `#(...)`)
        body_locals: Dict[str, ParamInfo] = {}
        for bp in body_params:
            if bp.name in existing_param_names:
                continue
            if not bp.is_local:
                params.append(bp)
                existing_param_names.add(bp.name)
            else:
                body_locals[bp.name] = bp

        # Transitive closure: keep body localparams referenced by ports or other kept params
        ref_blob = " ".join(
            [f"{p.packed_dim} {p.unpacked_dim} {p.data_type}" for p in ports]
            + [f"{p.data_type} {p.default_val}" for p in params]
        )
        added_locals: List[ParamInfo] = []
        changed = True
        while changed and body_locals:
            changed = False
            for lname in list(body_locals.keys()):
                if re.search(rf"\b{re.escape(lname)}\b", ref_blob):
                    lp = body_locals.pop(lname)
                    added_locals.append(lp)
                    ref_blob += f" {lp.data_type} {lp.default_val}"
                    changed = True
        # Preserve original declaration order of kept body localparams
        if added_locals:
            kept_set = {lp.name for lp in added_locals}
            for bp in body_params:
                if bp.name in kept_set:
                    params.append(bp)

        dut = DutInfo(
            module_name=top_module,
            dut_file=dut_file,
            pkg_imports=pkg_imports,
            params=params,
            ports=ports,
            include_dirs=list(include_dirs or []),
            defines=list(defines or []),
        )
        cls._detect_clk_and_rst(
            dut,
            clk_override=clk_override,
            rst_override=rst_override,
            rst_pol_override=rst_pol_override,
        )
        return dut

    @classmethod
    def _parse_param_list(cls, param_text: str, default_kind: str = "parameter") -> List[ParamInfo]:
        results: List[ParamInfo] = []
        sticky_kind = default_kind
        sticky_type = ""

        for raw_item in cls.split_top_level(param_text, ","):
            item = " ".join(raw_item.split()).strip()
            if not item or "=" not in item:
                continue
            lhs, rhs = item.split("=", 1)
            lhs, rhs = lhs.strip(), rhs.strip()

            kind_m = re.match(r"^(parameter|localparam)\b\s*(.*)$", lhs)
            if kind_m:
                sticky_kind = kind_m.group(1)
                rest = kind_m.group(2).strip()
                name_m = re.search(r"([a-zA-Z_]\w*)\s*$", rest)
                if not name_m:
                    continue
                p_name = name_m.group(1)
                sticky_type = rest[: name_m.start()].strip()
            else:
                name_m = re.search(r"([a-zA-Z_]\w*)\s*$", lhs)
                if not name_m:
                    continue
                p_name = name_m.group(1)
                explicit_type = lhs[: name_m.start()].strip()
                if explicit_type:
                    sticky_type = explicit_type

            results.append(
                ParamInfo(
                    name=p_name,
                    param_kind=sticky_kind,
                    data_type=sticky_type,
                    default_val=rhs,
                )
            )
        return results

    @staticmethod
    def _strip_enclosing_units(text: str) -> str:
        """Removes complete prior design units so their internal imports are not leaked."""
        out = text
        for kw in ("module", "macromodule", "package", "interface", "class", "program"):
            out = re.sub(
                rf"\b{kw}\b[\s\S]*?\bend{kw}\b",
                " ",
                out,
                flags=re.MULTILINE,
            )
        return out

    @staticmethod
    def _strip_subroutines(body_str: str) -> str:
        """Removes function/task/specify blocks so their local args don't pollute module ports."""
        out = body_str
        for kw in ("function", "task", "specify"):
            out = re.sub(
                rf"\b{kw}\b[\s\S]*?\bend{kw}\b",
                " ",
                out,
                flags=re.MULTILINE,
            )
        return out

    @staticmethod
    def _clean_body_stmt(stmt: str) -> str:
        """Normalizes whitespace and peels leading block-end/begin keywords without semicolons."""
        s = " ".join(stmt.split()).strip()
        lead_re = re.compile(
            r"^(?:end(?:case|generate|function|task)?|begin|generate)\b(?:\s*:\s*[A-Za-z_]\w*)?\s*"
        )
        while True:
            m = lead_re.match(s)
            if not m:
                break
            s = s[m.end() :].strip()
        return s

    @classmethod
    def _parse_body_params(cls, body_str: str, has_hash_params: bool) -> List[ParamInfo]:
        results: List[ParamInfo] = []
        filtered_body = cls._strip_subroutines(body_str)
        for stmt in cls.split_top_level(filtered_body, ";"):
            clean_stmt = cls._clean_body_stmt(stmt)
            m = re.match(r"^(parameter|localparam)\b", clean_stmt)
            if not m:
                continue
            kw = m.group(1)
            effective_kind = "localparam" if (has_hash_params and kw == "parameter") else kw
            parsed = cls._parse_param_list(clean_stmt, default_kind=kw)
            for p in parsed:
                p.param_kind = effective_kind
                results.append(p)
        return results

    @classmethod
    def _extract_leading_dims(cls, text: str) -> Tuple[str, str]:
        dims: List[str] = []
        cursor = 0
        n_len = len(text)
        while cursor < n_len:
            while cursor < n_len and text[cursor].isspace():
                cursor += 1
            if cursor < n_len and text[cursor] == "[":
                content, cursor = cls.extract_balanced(text, cursor, "[", "]")
                dims.append(f"[{content.strip()}]")
            else:
                break
        return "".join(dims), text[cursor:].strip()

    @classmethod
    def _parse_decl_prefix(cls, prefix: str) -> Tuple[str, bool, str]:
        rem = prefix.strip()
        data_type = "logic"
        is_signed = False

        if rem.startswith("var "):
            rem = rem[4:].strip()

        dbl_m = re.match(
            r"^(?:wire|tri|wand|wor|var)\s+((?:logic|reg|bit|byte|shortint|int|longint|integer)\b.*)$",
            rem,
        )
        if dbl_m:
            rem = dbl_m.group(1).strip()

        tok_m = re.match(r"^([a-zA-Z_]\w*(?:::[a-zA-Z_]\w*)?)\b\s*(.*)$", rem)
        if tok_m:
            first_tok = tok_m.group(1)
            after_tok = tok_m.group(2).strip()
            if first_tok == "signed":
                is_signed = True
                rem = after_tok
            elif first_tok == "unsigned":
                is_signed = False
                rem = after_tok
            else:
                data_type = first_tok
                rem = after_tok
                sign_m = re.match(r"^(signed|unsigned)\b\s*(.*)$", rem)
                if sign_m:
                    is_signed = sign_m.group(1) == "signed"
                    rem = sign_m.group(2).strip()

        packed_dim, _ = cls._extract_leading_dims(rem)
        return data_type, is_signed, packed_dim

    @classmethod
    def _parse_name_and_unpacked(cls, decl_tail: str) -> Tuple[str, str]:
        lhs = cls.split_top_level(decl_tail, "=")[0].strip()
        m = re.match(r"^([a-zA-Z_]\w*)\s*(.*)$", lhs)
        if not m:
            raise ValueError(f"Cannot extract port identifier from '{decl_tail}'")
        name = m.group(1)
        unpacked_dim, _ = cls._extract_leading_dims(m.group(2))
        return name, unpacked_dim

    @classmethod
    def _split_prefix_and_decl(cls, rest_after_dir: str) -> Tuple[str, str]:
        lhs = cls.split_top_level(rest_after_dir, "=")[0].strip()
        idx = len(lhs)
        while idx > 0:
            while idx > 0 and lhs[idx - 1].isspace():
                idx -= 1
            if idx > 0 and lhs[idx - 1] == "]":
                depth = 0
                pos = idx - 1
                while pos >= 0:
                    if lhs[pos] == "]":
                        depth += 1
                    elif lhs[pos] == "[":
                        depth -= 1
                        if depth == 0:
                            break
                    pos -= 1
                if pos < 0:
                    break
                idx = pos
            else:
                break

        head = lhs[:idx].rstrip()
        id_m = re.search(r"([a-zA-Z_]\w*)\s*$", head)
        if not id_m:
            raise ValueError(f"Malformed port declaration: '{rest_after_dir}'")
        prefix = head[: id_m.start()].strip()
        name_and_tail = rest_after_dir[id_m.start() :].strip()
        return prefix, name_and_tail

    @classmethod
    def _parse_ports(cls, port_header_str: str, body_str: str) -> List[PortInfo]:
        header_items = cls.split_top_level(port_header_str, ",")
        if not header_items:
            return []

        is_ansi = any(
            re.match(r"^(input|output|inout)\b", " ".join(it.split()))
            for it in header_items
        )

        if is_ansi:
            ports: List[PortInfo] = []
            sticky_dir = "input"
            sticky_type = "logic"
            sticky_signed = False
            sticky_packed = ""

            for raw_it in header_items:
                it = " ".join(raw_it.split()).strip()
                if not it:
                    continue
                dir_m = re.match(r"^(input|output|inout)\b\s*(.*)$", it)
                if dir_m:
                    sticky_dir = dir_m.group(1)
                    rest = dir_m.group(2).strip()
                    prefix, name_tail = cls._split_prefix_and_decl(rest)
                    sticky_type, sticky_signed, sticky_packed = cls._parse_decl_prefix(prefix)
                    p_name, unpacked = cls._parse_name_and_unpacked(name_tail)
                else:
                    prefix, name_tail = cls._split_prefix_and_decl(it)
                    if prefix:
                        sticky_type, sticky_signed, sticky_packed = cls._parse_decl_prefix(prefix)
                    p_name, unpacked = cls._parse_name_and_unpacked(name_tail)

                ports.append(
                    PortInfo(
                        name=p_name,
                        direction=sticky_dir,
                        data_type=sticky_type,
                        is_signed=sticky_signed,
                        packed_dim=sticky_packed,
                        unpacked_dim=unpacked,
                    )
                )
            return ports

        # Non-ANSI style
        ordered_names: List[str] = []
        for raw_it in header_items:
            it = " ".join(raw_it.split()).strip()
            if re.match(r"^[a-zA-Z_]\w*$", it):
                ordered_names.append(it)

        port_map: Dict[str, PortInfo] = {}
        filtered_body = cls._strip_subroutines(body_str)
        for stmt in cls.split_top_level(filtered_body, ";"):
            clean_stmt = cls._clean_body_stmt(stmt)
            dir_m = re.match(r"^(input|output|inout)\b\s*(.*)$", clean_stmt)
            if dir_m:
                p_dir = dir_m.group(1)
                sub_items = cls.split_top_level(dir_m.group(2), ",")
                if not sub_items:
                    continue
                prefix, first_name_tail = cls._split_prefix_and_decl(sub_items[0])
                d_type, d_signed, d_packed = cls._parse_decl_prefix(prefix)
                first_name, first_unpacked = cls._parse_name_and_unpacked(first_name_tail)
                port_map[first_name] = PortInfo(
                    name=first_name,
                    direction=p_dir,
                    data_type=d_type,
                    is_signed=d_signed,
                    packed_dim=d_packed,
                    unpacked_dim=first_unpacked,
                )
                for extra in sub_items[1:]:
                    e_name, e_unpacked = cls._parse_name_and_unpacked(extra)
                    port_map[e_name] = PortInfo(
                        name=e_name,
                        direction=p_dir,
                        data_type=d_type,
                        is_signed=d_signed,
                        packed_dim=d_packed,
                        unpacked_dim=e_unpacked,
                    )
                continue

            ref_m = re.match(r"^(reg|logic|wire)\b\s*(.*)$", clean_stmt)
            if ref_m:
                r_type = ref_m.group(1)
                sub_items = cls.split_top_level(ref_m.group(2), ",")
                if not sub_items:
                    continue
                prefix, first_name_tail = cls._split_prefix_and_decl(f"{r_type} {sub_items[0]}")
                _, r_signed, r_packed = cls._parse_decl_prefix(prefix)
                first_name, first_unpacked = cls._parse_name_and_unpacked(first_name_tail)
                candidates = [(first_name, first_unpacked)] + [
                    cls._parse_name_and_unpacked(ex) for ex in sub_items[1:]
                ]
                for c_name, c_unpacked in candidates:
                    if c_name in port_map:
                        port_map[c_name].data_type = r_type
                        if r_signed:
                            port_map[c_name].is_signed = True
                        if r_packed and not port_map[c_name].packed_dim:
                            port_map[c_name].packed_dim = r_packed
                        if c_unpacked and not port_map[c_name].unpacked_dim:
                            port_map[c_name].unpacked_dim = c_unpacked

        return [port_map[name] for name in ordered_names if name in port_map]

    @classmethod
    def _detect_clk_and_rst(
        cls,
        dut: DutInfo,
        clk_override: Optional[str],
        rst_override: Optional[str],
        rst_pol_override: Optional[str],
    ) -> None:
        in_ports = [p for p in dut.ports if p.direction == "input"]
        in_names = {p.name: p for p in in_ports}

        # 1. Clock detection
        if clk_override:
            dut.clk_name = clk_override
            dut.has_clk_port = clk_override in in_names
            if not dut.has_clk_port:
                print(
                    f"[WARN] Specified --clk '{clk_override}' not found in DUT input ports; "
                    f"using it as TB-only clock.",
                    file=sys.stderr,
                )
        else:
            clk_exact = [
                "clk", "clk_i", "i_clk", "clock", "aclk", "pclk", "hclk", "sclk", "sys_clk"
            ]
            found_clk: Optional[str] = None
            for cand in clk_exact:
                for p in in_ports:
                    if p.is_scalar and p.name.lower() == cand:
                        found_clk = p.name
                        break
                if found_clk:
                    break
            if not found_clk:
                for p in in_ports:
                    if p.is_scalar and re.search(r"(?:^|_)(?:clk|clock)(?:$|_)", p.name.lower()):
                        found_clk = p.name
                        break
            if found_clk:
                dut.clk_name = found_clk
                dut.has_clk_port = True
            else:
                dut.clk_name = "tb_clk"
                dut.has_clk_port = False
                print(
                    "[WARN] No clock port auto-detected in DUT; defaulting to TB clock 'tb_clk'. "
                    "Use --clk <name> to override.",
                    file=sys.stderr,
                )

        # 2. Reset & polarity detection
        if rst_override:
            dut.rst_name = rst_override
            dut.has_rst_port = rst_override in in_names
            if not dut.has_rst_port:
                print(
                    f"[WARN] Specified --rst '{rst_override}' not found in DUT input ports; "
                    f"using it as TB-only reset.",
                    file=sys.stderr,
                )
        else:
            rst_exact = [
                "rst_n", "rstn", "reset_n", "resetn", "aresetn", "presetn", "hresetn",
                "rst_ni", "i_rst_n", "arst_n", "srst_n",
                "rst", "reset", "rst_i", "i_rst", "arst", "srst",
            ]
            found_rst: Optional[str] = None
            for cand in rst_exact:
                for p in in_ports:
                    if p.name == dut.clk_name or not p.is_scalar:
                        continue
                    if p.name.lower() == cand:
                        found_rst = p.name
                        break
                if found_rst:
                    break
            if not found_rst:
                for p in in_ports:
                    if p.name == dut.clk_name or not p.is_scalar:
                        continue
                    if re.search(r"(?:^|_)(?:a?rst|a?reset)n?(?:_[nbil]|i)?$", p.name.lower()):
                        found_rst = p.name
                        break
            if found_rst:
                dut.rst_name = found_rst
                dut.has_rst_port = True
            else:
                dut.rst_name = "tb_rst_n"
                dut.has_rst_port = False
                print(
                    "[WARN] No reset port auto-detected in DUT; defaulting to active-low "
                    "TB reset 'tb_rst_n'. Use --rst / --rst_pol to override.",
                    file=sys.stderr,
                )

        if rst_pol_override:
            dut.rst_pol = rst_pol_override.lower()
        else:
            rn_low = dut.rst_name.lower()
            is_active_low = (
                rn_low.endswith(("_n", "_b", "_l", "_ni", "_bi", "_li"))
                or any(tok in rn_low for tok in ("rstn", "resetn", "rst_n", "reset_n"))
            )
            dut.rst_pol = "low" if is_active_low else "high"


# ==============================================================================
# Rendering Context Builder (Scalar `@@VAR_NAME@@` + Structured `@@FOR/@@IF` Data)
# ==============================================================================

def _expand_foreach(port: PortInfo, expr_base: str, indent: str, body_fn) -> List[str]:
    """Generates element-wise SV statements, wrapping in `foreach` for unpacked arrays."""
    ndims = len(port.unpacked_dim_list)
    if ndims == 0:
        return [indent + line for line in body_fn("", [])]
    indices = [f"i{k}" for k in range(ndims)]
    sub = "".join(f"[{idx}]" for idx in indices)
    inner = [indent + "    " + line for line in body_fn(sub, indices)]
    return [f"{indent}foreach ({expr_base}[{', '.join(indices)}]) begin"] + inner + [f"{indent}end"]


class UtContextBuilder:
    """Constructs scalar `@@VAR_NAME@@` context and structured `@@FOR`/`@@IF` data."""

    @classmethod
    def build(cls, dut: DutInfo) -> Tuple[Dict[str, str], Dict[str, Any]]:
        ctx: Dict[str, str] = {}

        # Basic metadata & clock/reset
        ctx["TOP_MODULE"] = dut.module_name
        ctx["TOP_MODULE_UPPER"] = dut.module_name.upper()
        ctx["DUT_FILE_PATH"] = dut.dut_file.resolve().as_posix()
        ctx["GEN_TIMESTAMP"] = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
        ctx["PKG_IMPORTS"] = (
            "\n".join(f"    {imp}" for imp in dut.pkg_imports)
            if dut.pkg_imports
            else "    // No external package imports detected in DUT"
        )

        # RTL filelist extras (+incdir+, +define+)
        rtl_extra_lines: List[str] = []
        for inc_d in dut.include_dirs:
            rtl_extra_lines.append(f"+incdir+{inc_d.resolve().as_posix()}")
        for dfn in dut.defines:
            rtl_extra_lines.append(f"+define+{dfn}")
        ctx["RTL_EXTRA_LINES"] = (
            "\n".join(rtl_extra_lines)
            if rtl_extra_lines
            else "// (No -I / -D options specified)"
        )

        ctx["CLK_NAME"] = dut.clk_name
        ctx["RST_NAME"] = dut.rst_name
        ctx["RST_POL"] = dut.rst_pol
        ctx["RST_ACTIVE_EDGE"] = "negedge" if dut.rst_pol == "low" else "posedge"
        ctx["RST_ACTIVE_VAL"] = "1'b0" if dut.rst_pol == "low" else "1'b1"
        ctx["RST_INACTIVE_VAL"] = "1'b1" if dut.rst_pol == "low" else "1'b0"
        ctx["SVA_DISABLE_EXPR"] = f"!{dut.rst_name}" if dut.rst_pol == "low" else dut.rst_name

        # Parameters
        if dut.params:
            ctx["PKG_PARAM_DECLS"] = "\n".join(
                f"    {p.decl_str(with_semicolon=True)}" for p in dut.params
            )
            if_param_lines = ",\n".join(
                f"    {p.decl_str(with_semicolon=False)}" for p in dut.params
            )
            ctx["IF_PARAM_DECL"] = f"#(\n{if_param_lines}\n) "
        else:
            ctx["PKG_PARAM_DECLS"] = "    // No parameters declared in DUT"
            ctx["IF_PARAM_DECL"] = ""

        overridable_params = [p for p in dut.params if not p.is_local]
        if overridable_params:
            inst_lines = ",\n".join(f"        .{p.name}({p.name})" for p in overridable_params)
            ctx["IF_PARAM_INST"] = f" #(\n{inst_lines}\n    )"
        else:
            ctx["IF_PARAM_INST"] = ""

        # Classify non-clk/non-rst ports
        sig_ports = [
            p for p in dut.ports
            if not (
                (dut.has_clk_port and p.name == dut.clk_name)
                or (dut.has_rst_port and p.name == dut.rst_name)
            )
        ]
        ctx["FLOW"] = flow.render(dut.flow, {p.name:p.direction for p in sig_ports if p.is_scalar})
        in_ports = [p for p in sig_ports if p.direction == "input"]
        out_ports = [p for p in sig_ports if p.direction == "output"]
        inout_ports = [p for p in sig_ports if p.direction == "inout"]

        # Interface signal declarations with 0ns `ut_enabled` async-reset hardware gating!
        # For unpacked arrays or custom types, declare a pre-initialized `ut_zero_<p>` variable
        # so the continuous `assign` ternary never uses an untyped `'{default: '0}` expression.
        if_sig_lines: List[str] = []
        if_zero_init_lines: List[str] = []
        drv_cb_lines: List[str] = []
        mon_cb_lines: List[str] = []
        rst_sig_lines: List[str] = []

        for p in in_ports:
            unp = f" {p.unpacked_dim}" if p.unpacked_dim else ""
            if_sig_lines.append(f"    {p.sv_var_type()} {p.name}{unp};")
            if_sig_lines.append(f"    {p.sv_var_type()} ut_drv_{p.name}{unp};")
            if p.has_unpacked or p.is_custom_type:
                if_sig_lines.append(f"    {p.sv_var_type()} ut_zero_{p.name}{unp};")
                if not p.is_custom_type:
                    if_zero_init_lines.append(f"        ut_zero_{p.name} = {p.zero_literal()};")
                if_sig_lines.append(
                    f"    assign {p.name} = ut_enabled ? ut_drv_{p.name} : ut_zero_{p.name};"
                )
            else:
                if_sig_lines.append(
                    f"    assign {p.name} = ut_enabled ? ut_drv_{p.name} : '0;"
                )
            drv_cb_lines.append(f"        output {p.name} = ut_drv_{p.name};")
            mon_cb_lines.append(f"        input  {p.name};")
            if p.has_unpacked or p.is_custom_type:
                rst_sig_lines.append(f"        drv_cb.{p.name} <= ut_zero_{p.name};")
            else:
                rst_sig_lines.append(f"        drv_cb.{p.name} <= '0;")

        for p in out_ports:
            unp = f" {p.unpacked_dim}" if p.unpacked_dim else ""
            if_sig_lines.append(f"    {p.sv_var_type()} {p.name}{unp};")
            drv_cb_lines.append(f"        input  {p.name};")
            mon_cb_lines.append(f"        input  {p.name};")

        for p in inout_ports:
            unp = f" {p.unpacked_dim}" if p.unpacked_dim else ""
            if_sig_lines.append(f"    {p.sv_net_type()} {p.name}{unp};")
            if_sig_lines.append(f"    {p.sv_var_type()} ut_drv_{p.name}{unp};")
            if_sig_lines.append(f"    logic ut_oe_{p.name};")
            if not p.has_unpacked:
                if_sig_lines.append(
                    f"    assign {p.name} = (ut_enabled && ut_oe_{p.name}) ? ut_drv_{p.name} : 'z;"
                )
            else:
                # Multi-dim unpacked inout tri-state expansion
                g_indent = "    "
                el_idx = ""
                for di in range(len(p.unpacked_dim_list)):
                    gn = f"g_{di}"
                    if_sig_lines.append(
                        f"{g_indent}for (genvar {gn} = $low({p.name}, {di+1}); {gn} <= $high({p.name}, {di+1}); {gn}++) begin : gen_io_{p.name}_{di}"
                    )
                    g_indent += "    "
                    el_idx += f"[{gn}]"
                if_sig_lines.append(
                    f"{g_indent}assign {p.name}{el_idx} = (ut_enabled && ut_oe_{p.name}) ? ut_drv_{p.name}{el_idx} : 'z;"
                )
                for _ in range(len(p.unpacked_dim_list)):
                    g_indent = g_indent[:-4]
                    if_sig_lines.append(f"{g_indent}end")
            drv_cb_lines.append(f"        output {p.name}_drv = ut_drv_{p.name};")
            drv_cb_lines.append(f"        output {p.name}_oe  = ut_oe_{p.name};")
            drv_cb_lines.append(f"        input  {p.name};")
            mon_cb_lines.append(f"        input  {p.name};")
            mon_cb_lines.append(f"        input  {p.name}_oe = ut_oe_{p.name};")
            rst_sig_lines.append(f"        drv_cb.{p.name}_drv <= {p.zero_literal()};")
            rst_sig_lines.append(f"        drv_cb.{p.name}_oe  <= 1'b0;")

        ctx["IF_SIGNAL_DECLS"] = (
            "\n".join(if_sig_lines) if if_sig_lines else "    // No data ports in DUT"
        )
        ctx["IF_ZERO_INIT_BODY"] = (
            "\n".join(if_zero_init_lines)
            if if_zero_init_lines
            else "        // No unpacked-array zero constants required"
        )
        ctx["IF_DRV_CB_SIGNALS"] = (
            "\n".join(drv_cb_lines) if drv_cb_lines else "        // No synchronous signals"
        )
        ctx["IF_MON_CB_SIGNALS"] = (
            "\n".join(mon_cb_lines) if mon_cb_lines else "        // No synchronous signals"
        )
        ctx["IF_RESET_SIGS_BODY"] = (
            "\n".join(rst_sig_lines) if rst_sig_lines else "        // No input ports to reset"
        )

        # TB inout comment / tri-state control guidance
        if inout_ports:
            io_names = ", ".join(p.name for p in inout_ports)
            ctx["TB_INOUT_COMMENT_OR_LOGIC"] = (
                f"    // Inout tri-state hardware gate (ut_enabled && ut_oe_<io>) wired in dut_if for: {io_names}\n"
                f"    // Drive txn.<io>_oe = 1'b1 and txn.<io>_drv = val via Driver; async reset forces 'z in 0ns."
            )
        else:
            ctx["TB_INOUT_COMMENT_OR_LOGIC"] = (
                "    // Inout tri-state reference example (no inout ports detected in current DUT):\n"
                "    // wire [DATA_W-1:0] pad_io = (ut_enabled && pad_oe) ? pad_drv : 'z;"
            )

        # DUT instantiation connections in tb_top
        conn_lines: List[str] = []
        for p in dut.ports:
            if dut.has_clk_port and p.name == dut.clk_name:
                conn_lines.append(f"        .{p.name}({dut.clk_name})")
            elif dut.has_rst_port and p.name == dut.rst_name:
                conn_lines.append(f"        .{p.name}({dut.rst_name})")
            else:
                conn_lines.append(f"        .{p.name}(dut_if_inst.{p.name})")
        ctx["DUT_PORT_CONNS"] = ",\n".join(conn_lines)

        # SVA module ports, bind connections, and assertions (supports multi-dim arrays + valid gating)
        sva_port_lines: List[str] = [
            f"    input logic {dut.clk_name}",
            f"    input logic {dut.rst_name}",
        ]
        sva_bind_lines: List[str] = [
            f"        .{dut.clk_name}({dut.clk_name if dut.has_clk_port else 'tb_top.' + dut.clk_name})",
            f"        .{dut.rst_name}({dut.rst_name if dut.has_rst_port else 'tb_top.' + dut.rst_name})",
        ]
        for p in sig_ports:
            unp = f" {p.unpacked_dim}" if p.unpacked_dim else ""
            sva_port_lines.append(f"    input {p.sv_var_type()} {p.name}{unp}")
            sva_bind_lines.append(f"        .{p.name}({p.name})")
        ctx["SVA_PORT_DECLS"] = ",\n".join(sva_port_lines)
        ctx["SVA_BIND_CONNS"] = ",\n".join(sva_bind_lines)

        sva_checks: List[str] = []
        for p in out_ports:
            if not p.has_unpacked:
                sva_checks.append(
                    f"    property p_no_xz_{p.name};\n"
                    f"        @(posedge {dut.clk_name}) disable iff ({ctx['SVA_DISABLE_EXPR']})\n"
                    f"        !$isunknown({p.name});\n"
                    f"    endproperty\n"
                    f"    a_no_xz_{p.name}: assert property (p_no_xz_{p.name})\n"
                    f"        else report_sva_error(\"a_no_xz_{p.name}\", $sformatf(\"Output '{p.name}' contains X/Z at time %0t\", $time));"
                )
            else:
                blk: List[str] = []
                g_ind = "    "
                el_expr = p.name
                for di in range(len(p.unpacked_dim_list)):
                    gn = f"g{di}"
                    blk.append(
                        f"{g_ind}for (genvar {gn} = $low({p.name}, {di+1}); {gn} <= $high({p.name}, {di+1}); {gn}++) begin : gen_sva_{p.name}_{di}"
                    )
                    g_ind += "    "
                    el_expr += f"[{gn}]"
                blk.append(
                    f"{g_ind}a_no_xz_{p.name}: assert property (@(posedge {dut.clk_name}) disable iff ({ctx['SVA_DISABLE_EXPR']}) !$isunknown({el_expr}))\n"
                    f"{g_ind}    else report_sva_error(\"a_no_xz_{p.name}\", $sformatf(\"Output array '{p.name}' element contains X/Z at time %0t\", $time));"
                )
                for _ in range(len(p.unpacked_dim_list)):
                    g_ind = g_ind[:-4]
                    blk.append(f"{g_ind}end")
                sva_checks.append("\n".join(blk))

        ctx["SVA_AUTO_CHECKS"] = (
            "\n\n".join(sva_checks)
            if sva_checks
            else "    // No output ports detected for automatic X/Z assertions"
        )

        # Transaction (`dut_txn.sv`) fields, per-field check_<out> masks, copy, compare, sprint, scb diff
        txn_in_lines: List[str] = []
        txn_out_lines: List[str] = []
        constraint_lines: List[str] = []
        copy_lines: List[str] = []
        compare_lines: List[str] = []
        sprint_in_lines: List[str] = []
        sprint_out_lines: List[str] = []
        scb_diff_lines: List[str] = []

        for p in in_ports:
            unp = f" {p.unpacked_dim}" if p.unpacked_dim else ""
            txn_in_lines.append(f"    rand {p.sv_var_type()} {p.name}{unp};")
            copy_lines.append(f"        this.{p.name} = rhs.{p.name};")
            val_fmt = "%p" if p.is_custom_type else "0x%0h"
            sprint_in_lines.extend(
                _expand_foreach(
                    p, f"this.{p.name}", "        ",
                    lambda sub, idxs, nm=p.name, vf=val_fmt: [
                        f's = {{s, $sformatf("{nm}' + ''.join('[%0d]' for _ in idxs) + f'={vf} ", '
                        + (", ".join(idxs + [f"this.{nm}{sub}"])) + ")};"
                    ],
                )
            )

        for p in inout_ports:
            unp = f" {p.unpacked_dim}" if p.unpacked_dim else ""
            txn_in_lines.append(f"    rand {p.sv_var_type()} {p.name}_drv{unp};")
            txn_in_lines.append(f"    rand logic {p.name}_oe;")
            txn_out_lines.append(f"    {p.sv_var_type()} {p.name}{unp};")
            txn_out_lines.append(f"    bit check_{p.name} = 1'b0;")
            constraint_lines.append(f"        soft {p.name}_oe == 1'b0;")
            copy_lines.append(f"        this.{p.name}_drv   = rhs.{p.name}_drv;")
            copy_lines.append(f"        this.{p.name}_oe    = rhs.{p.name}_oe;")
            copy_lines.append(f"        this.{p.name}       = rhs.{p.name};")
            copy_lines.append(f"        this.check_{p.name} = rhs.check_{p.name};")
            sprint_in_lines.append(
                f'        s = {{s, $sformatf("{p.name}_oe=%0b ", this.{p.name}_oe)}};'
            )
            sprint_in_lines.extend(
                _expand_foreach(
                    p, f"this.{p.name}_drv", "        ",
                    lambda sub, idxs, nm=p.name: [
                        f's = {{s, $sformatf("{nm}_drv' + ''.join('[%0d]' for _ in idxs) + '=0x%0h ", '
                        + (", ".join(idxs + [f"this.{nm}_drv{sub}"])) + ")};"
                    ],
                )
            )
            sprint_out_lines.extend(
                _expand_foreach(
                    p, f"this.{p.name}", "        ",
                    lambda sub, idxs, nm=p.name: [
                        f's = {{s, $sformatf("{nm}' + ''.join('[%0d]' for _ in idxs) + '=0x%0h ", '
                        + (", ".join(idxs + [f"this.{nm}{sub}"])) + ")};"
                    ],
                )
            )

        for p in out_ports:
            unp = f" {p.unpacked_dim}" if p.unpacked_dim else ""
            txn_out_lines.append(f"    {p.sv_var_type()} {p.name}{unp};")
            txn_out_lines.append(f"    bit check_{p.name} = 1'b0;")
            copy_lines.append(f"        this.{p.name}       = rhs.{p.name};")
            copy_lines.append(f"        this.check_{p.name} = rhs.check_{p.name};")
            val_fmt = "%p" if p.is_custom_type else "0x%0h"
            sprint_out_lines.extend(
                _expand_foreach(
                    p, f"this.{p.name}", "        ",
                    lambda sub, idxs, nm=p.name, vf=val_fmt: [
                        f's = {{s, $sformatf("{nm}' + ''.join('[%0d]' for _ in idxs) + f'={vf} ", '
                        + (", ".join(idxs + [f"this.{nm}{sub}"])) + ")};"
                    ],
                )
            )

        for p in out_ports + inout_ports:
            val_fmt = "%p" if p.is_custom_type else "0x%0h"
            compare_lines.append(f"        if (this.check_{p.name}) begin")
            compare_lines.extend(
                _expand_foreach(
                    p, f"this.{p.name}", "            ",
                    lambda sub, idxs, nm=p.name: [
                        "checked_cnt++;",
                        f"if (this.{nm}{sub} !== rhs.{nm}{sub}) all_match = 1'b0;",
                    ],
                )
            )
            compare_lines.append("        end")

            scb_diff_lines.append(f"        if (!exp.check_{p.name}) begin")
            scb_diff_lines.append(
                f'            diff_s = {{diff_s, $sformatf("  [SKIP] %-20s | (check_{p.name}=0)\\n", "{p.name}")}};'
            )
            scb_diff_lines.append("        end else begin")
            scb_diff_lines.extend(
                _expand_foreach(
                    p, f"exp.{p.name}", "            ",
                    lambda sub, idxs, nm=p.name, vf=val_fmt: [
                        f"if (exp.{nm}{sub} !== act.{nm}{sub})",
                        f'    diff_s = {{diff_s, $sformatf("  [DIFF] %-20s | EXP: {vf} | ACT: {vf}\\n", '
                        + (f'$sformatf("{nm}' + ''.join('[%0d]' for _ in idxs) + '", ' + ", ".join(idxs) + ')' if idxs else f'"{nm}"')
                        + f", exp.{nm}{sub}, act.{nm}{sub})}};",
                        "else",
                        f'    diff_s = {{diff_s, $sformatf("  [ OK ] %-20s | EXP: {vf} | ACT: {vf}\\n", '
                        + (f'$sformatf("{nm}' + ''.join('[%0d]' for _ in idxs) + '", ' + ", ".join(idxs) + ')' if idxs else f'"{nm}"')
                        + f", exp.{nm}{sub}, act.{nm}{sub})}};",
                    ],
                )
            )
            scb_diff_lines.append("        end")

        ctx["TXN_IN_RAND_DECLS"] = (
            "\n".join(txn_in_lines) if txn_in_lines else "    // No input payload signals"
        )
        ctx["TXN_OUT_DECLS"] = (
            "\n".join(txn_out_lines) if txn_out_lines else "    // No output signals"
        )
        ctx["TXN_DEFAULT_CONSTRAINTS"] = (
            "\n".join(constraint_lines)
            if constraint_lines
            else "        // Add default soft constraints here"
        )
        ctx["TXN_COPY_BODY"] = (
            "\n".join(copy_lines) if copy_lines else "        // No port fields to copy"
        )
        ctx["TXN_COMPARE_BODY"] = (
            "\n".join(compare_lines) if compare_lines else "        // No output payload fields"
        )
        ctx["TXN_SPRINT_IN_BODY"] = (
            "\n".join(sprint_in_lines) if sprint_in_lines else '        s = {s, "(no inputs) "};'
        )
        ctx["TXN_SPRINT_OUT_BODY"] = (
            "\n".join(sprint_out_lines) if sprint_out_lines else '        s = {s, "(no outputs)"};'
        )
        ctx["SCB_DIFF_BODY"] = (
            "\n".join(scb_diff_lines)
            if scb_diff_lines
            else '        diff_s = {diff_s, "  (No comparable output ports)\\n"};'
        )

        # Driver payload and idle assignments (all input ports treated uniformly; user customizes control pins via TODO)
        drv_payload_lines: List[str] = [
            "        vif.drv_cb.ut_drive_epoch <= vif.ut_epoch;",
            "        vif.drv_cb.ut_valid_slot  <= 1'b1;",
        ]
        drv_idle_lines: List[str] = [
            "        vif.drv_cb.ut_drive_epoch <= vif.ut_epoch;",
            "        vif.drv_cb.ut_valid_slot  <= 1'b0;",
        ]

        for p in in_ports:
            guard = f'if (dut_protocol::SINK != "{p.name}") ' if p.is_scalar else ''
            drv_payload_lines.append(f"        {guard}vif.drv_cb.{p.name} <= txn.{p.name};")
            if p.has_unpacked or p.is_custom_type:
                drv_idle_lines.append(f"        vif.drv_cb.{p.name} <= vif.ut_zero_{p.name};")
            else:
                drv_idle_lines.append(f"        {guard}vif.drv_cb.{p.name} <= '0;")

        for p in inout_ports:
            drv_payload_lines.append(f"        vif.drv_cb.{p.name}_drv <= txn.{p.name}_drv;")
            drv_payload_lines.append(f"        vif.drv_cb.{p.name}_oe  <= txn.{p.name}_oe;")
            drv_idle_lines.append(f"        vif.drv_cb.{p.name}_oe  <= 1'b0;")

        ctx["DRV_DRIVE_PAYLOAD_BODY"] = "\n".join(drv_payload_lines)
        ctx["DRV_DRIVE_IDLE_BODY"] = "\n".join(drv_idle_lines)

        # Monitor sample bodies
        mon_in_lines = [f"        in_txn.{p.name} = vif.mon_cb.{p.name};" for p in in_ports] + [
            f"        in_txn.{p.name}_oe = vif.mon_cb.{p.name}_oe;" for p in inout_ports
        ]
        mon_out_lines = [f"        out_txn.{p.name} = vif.mon_cb.{p.name};" for p in out_ports] + [
            f"        out_txn.{p.name} = vif.mon_cb.{p.name};" for p in inout_ports
        ]
        ctx["MON_SAMPLE_IN_BODY"] = "\n".join(mon_in_lines) if mon_in_lines else "        // No input ports"
        ctx["MON_SAMPLE_OUT_BODY"] = "\n".join(mon_out_lines) if mon_out_lines else "        // No output ports"

        # RM default output initialization
        rm_init_lines: List[str] = []
        for p in out_ports:
            if p.is_custom_type:
                rm_init_lines.append(f"        // Custom typedef '{p.name}': keep default-initialized value")
            else:
                rm_init_lines.append(f"        exp_txn.{p.name} = {p.zero_literal()};")
        for p in inout_ports:
            rm_init_lines.append(f"        exp_txn.{p.name} = {p.zero_literal()};")
        ctx["RM_DEFAULT_CALC_BODY"] = "\n".join(rm_init_lines) if rm_init_lines else "        // No output fields"

        # Stimulus library (`directed_stim`, `boundary_stim`, `toggle_stim`) bodies (lint-clean width casts + 8-space indent)
        dir_lines: List[str] = []
        bnd_lines: List[str] = []
        tog_lines: List[str] = []

        for idx_p, p in enumerate(in_ports):
            if p.is_custom_type:
                dir_lines.append(f"        // Custom typedef '{p.name}': keep randomized value")
                bnd_lines.append(f"        // Custom typedef '{p.name}': keep randomized value")
                tog_lines.append(f"        // Custom typedef '{p.name}': keep randomized value")
                continue
            if p.is_scalar:
                dir_lines.append(f"        txn.{p.name} = 1'(step_idx + {idx_p});")
                bnd_lines.append(f"        txn.{p.name} = step_idx[0];")
                tog_lines.append(f"        txn.{p.name} = ~step_idx[0];")
            else:
                dir_lines.extend(
                    _expand_foreach(
                        p, f"txn.{p.name}", "        ",
                        lambda sub, idxs, nm=p.name, k=idx_p: [
                            f"txn.{nm}{sub} = $bits(txn.{nm}{sub})'(step_idx + {k}" + ("".join(f" + {ix}" for ix in idxs)) + ");"
                        ],
                    )
                )
                bnd_lines.extend(
                    _expand_foreach(
                        p, f"txn.{p.name}", "        ",
                        lambda sub, idxs, nm=p.name: [
                            "case (corner_sel)",
                            f"    3'd0: txn.{nm}{sub} = '0;",
                            f"    3'd1: txn.{nm}{sub} = '1;",
                            f"    3'd2: txn.{nm}{sub} = $bits(txn.{nm}{sub})'(1'b1);",
                            f"    3'd3: txn.{nm}{sub} = '1 - $bits(txn.{nm}{sub})'(1'b1);",
                            f"    3'd4: txn.{nm}{sub} = ($bits(txn.{nm}{sub})'(1'b1) << ($bits(txn.{nm}{sub}) - 1));",
                            f"    3'd5: txn.{nm}{sub} = ~($bits(txn.{nm}{sub})'(1'b1) << ($bits(txn.{nm}{sub}) - 1));",
                            "    default: ; // keep randomized value",
                            "endcase",
                        ],
                    )
                )
                tog_lines.extend(
                    _expand_foreach(
                        p, f"txn.{p.name}", "        ",
                        lambda sub, idxs, nm=p.name: [
                            "if (step_idx[0])",
                            f"    txn.{nm}{sub} = ~($bits(txn.{nm}{sub})'(1'b1) << ((step_idx >> 1) % $bits(txn.{nm}{sub})));",
                            "else",
                            f"    txn.{nm}{sub} = ($bits(txn.{nm}{sub})'(1'b1) << ((step_idx >> 1) % $bits(txn.{nm}{sub})));",
                        ],
                    )
                )

        ctx["STIM_DIRECTED_BODY"] = "\n".join(dir_lines) if dir_lines else "        // Keep randomized fields"
        ctx["STIM_BOUNDARY_BODY"] = "\n".join(bnd_lines) if bnd_lines else "        // Keep randomized fields"
        ctx["STIM_TOGGLE_BODY"] = "\n".join(tog_lines) if tog_lines else "        // Keep randomized fields"

        # Decoupled input (`cg_in`) & output (`cg_out`) functional coverage coverpoints & helpers
        cov_helper_lines: List[str] = []

        def _build_cov_group(ports_grp: List[PortInfo], sample_var: str) -> List[str]:
            grp_lines: List[str] = []
            has_real_cp = False
            for p in ports_grp:
                if p.is_custom_type:
                    grp_lines.append(
                        f"        // Custom typedef '{p.name}' skipped in generic covergroup; add domain coverpoints as needed"
                    )
                elif p.has_unpacked:
                    has_real_cp = True
                    cov_helper_lines.append(f"    function automatic bit [1:0] classify_{p.name}(dut_txn item);")
                    cov_helper_lines.append("        bit any_x = 1'b0, nonzero = 1'b0, nonones = 1'b0;")
                    cov_helper_lines.extend(
                        _expand_foreach(
                            p, f"item.{p.name}", "        ",
                            lambda sub, idxs, nm=p.name: [
                                f"any_x   |= $isunknown(item.{nm}{sub});",
                                f"nonzero |= (item.{nm}{sub} !== '0);",
                                f"nonones |= (item.{nm}{sub} !== '1);",
                            ],
                        )
                    )
                    cov_helper_lines.append("        return any_x ? 2'd3 : (!nonzero ? 2'd0 : (!nonones ? 2'd2 : 2'd1));")
                    cov_helper_lines.append("    endfunction")
                    grp_lines.append(
                        f"        cp_{p.name}_arr: coverpoint classify_{p.name}({sample_var}) {{\n"
                        f"            bins all_zero = {{2'd0}};\n"
                        f"            bins mid_val  = {{2'd1}};\n"
                        f"            bins all_ones = {{2'd2}};\n"
                        f"            bins has_xz   = {{2'd3}};\n"
                        f"        }}"
                    )
                elif p.is_scalar:
                    has_real_cp = True
                    grp_lines.append(
                        f"        cp_{p.name}: coverpoint {sample_var}.{p.name} {{\n"
                        f"            bins zero = {{1'b0}};\n"
                        f"            bins one  = {{1'b1}};\n"
                        f"            bins toggle_01 = (1'b0 => 1'b1);\n"
                        f"            bins toggle_10 = (1'b1 => 1'b0);\n"
                        f"        }}"
                    )
                elif p.is_signed:
                    has_real_cp = True
                    cov_helper_lines.append(f"    function automatic bit [2:0] classify_signed_{p.name}(dut_txn item);")
                    cov_helper_lines.append(f"        localparam int W = $bits(item.{p.name});")
                    cov_helper_lines.append("        logic signed [W-1:0] min_neg = W'(1'b1) << (W - 1);")
                    cov_helper_lines.append("        logic signed [W-1:0] max_pos = ~min_neg;")
                    cov_helper_lines.append(f"        if (item.{p.name} == '0)      return 3'd0;")
                    cov_helper_lines.append(f"        if (item.{p.name} == '1)      return 3'd1;")
                    cov_helper_lines.append(f"        if (item.{p.name} == min_neg) return 3'd2;")
                    cov_helper_lines.append(f"        if (item.{p.name} == max_pos) return 3'd3;")
                    cov_helper_lines.append("        return 3'd4;")
                    cov_helper_lines.append("    endfunction")
                    grp_lines.append(
                        f"        cp_{p.name}: coverpoint {sample_var}.{p.name} {{\n"
                        f"            option.auto_bin_max = 8;\n"
                        f"        }}\n"
                        f"        cp_{p.name}_corner: coverpoint classify_signed_{p.name}({sample_var}) {{\n"
                        f"            bins zero     = {{3'd0}};\n"
                        f"            bins neg_one  = {{3'd1}};\n"
                        f"            bins min_neg  = {{3'd2}};\n"
                        f"            bins max_pos  = {{3'd3}};\n"
                        f"            bins mid_vals = {{3'd4}};\n"
                        f"        }}"
                    )
                else:
                    has_real_cp = True
                    grp_lines.append(
                        f"        cp_{p.name}: coverpoint {sample_var}.{p.name} {{\n"
                        f"            option.auto_bin_max = 8;\n"
                        f"        }}\n"
                        f"        cp_{p.name}_corner: coverpoint "
                        f"({sample_var}.{p.name} == '0 ? 2'd0 : ({sample_var}.{p.name} == '1 ? 2'd2 : 2'd1)) {{\n"
                        f"            bins all_zero = {{2'd0}};\n"
                        f"            bins mid_val  = {{2'd1}};\n"
                        f"            bins all_ones = {{2'd2}};\n"
                        f"        }}"
                    )
            if not has_real_cp:
                grp_lines.append(
                    "        cp_handshake_seen: coverpoint 1'b1 {\n"
                    "            bins hit = {1'b1};\n"
                    "        }"
                )
            return grp_lines

        cov_in_lines = _build_cov_group(in_ports, "sample_in_txn")
        cov_out_lines = _build_cov_group(out_ports, "sample_out_txn")

        ctx["COV_HELPERS_BODY"] = (
            "\n".join(cov_helper_lines)
            if cov_helper_lines
            else "    // No unpacked array helper classifiers needed"
        )
        ctx["COV_IN_COVERPOINTS_BODY"] = "\n\n".join(cov_in_lines)
        ctx["COV_OUT_COVERPOINTS_BODY"] = "\n\n".join(cov_out_lines)

        # Structured data context for custom user templates using `@@FOR` / `@@IF` / `@@IFNOT`
        def _pdict(p: PortInfo) -> Dict[str, Any]:
            return {
                "name": p.name,
                "direction": p.direction,
                "sv_type": p.sv_var_type(),
                "packed_dim": p.packed_dim,
                "unpacked_dim": p.unpacked_dim,
                "is_scalar": p.is_scalar,
                "has_unpacked": p.has_unpacked,
            }

        data_ctx: Dict[str, Any] = {
            "params": [
                {"name": p.name, "kind": p.param_kind, "type": p.data_type, "default": p.default_val, "is_local": p.is_local}
                for p in dut.params
            ],
            "all_ports": [_pdict(p) for p in dut.ports],
            "data_inputs": [_pdict(p) for p in in_ports],
            "outputs": [_pdict(p) for p in out_ports],
            "inouts": [_pdict(p) for p in inout_ports],
            "has_params": bool(dut.params),
            "has_inouts": bool(inout_ports),
            "has_clk_port": dut.has_clk_port,
            "has_rst_port": dut.has_rst_port,
        }

        return ctx, data_ctx


# ==============================================================================
# Template Rendering Engine (`@@VAR_NAME@@` + Lightweight `@@FOR`/`@@IF` Directives)
# ==============================================================================

class TemplateEngine:
    """Renders `.tpl` files recursively with `@@VAR@@`, `@@FOR`, `@@IF`, `@@IFNOT`."""

    PLACEHOLDER_RE = re.compile(r"@@([A-Z0-9_]+)@@")
    FOR_RE = re.compile(r"@@FOR\s+(\w+)\s+IN\s+(\w+)@@")
    ENDFOR_RE = re.compile(r"@@ENDFOR@@")
    IF_RE = re.compile(r"@@IF\s+([\w\.]+)@@")
    IFNOT_RE = re.compile(r"@@IFNOT\s+([\w\.]+)@@")
    ENDIF_RE = re.compile(r"@@ENDIF@@")
    VAR_RE = re.compile(r"@@([A-Za-z0-9_]+)(?:\.([A-Za-z0-9_]+))?@@")
    BLOCK_TOKEN_RE = re.compile(
        r"@@(FOR\s+\w+\s+IN\s+\w+|ENDFOR|IF\s+[\w\.]+|IFNOT\s+[\w\.]+|ENDIF)@@"
    )
    LEFTOVER_RE = re.compile(r"@@[A-Za-z0-9_\.\s]+@@")

    @staticmethod
    def _truthy(val: Any) -> bool:
        if val is None:
            return False
        if isinstance(val, bool):
            return val
        if isinstance(val, (list, dict, str)):
            return len(val) > 0
        return bool(val)

    @classmethod
    def _find_block_end(cls, text: str, start: int, kind: str) -> Tuple[Optional[str], int]:
        want = "ENDFOR" if kind == "FOR" else "ENDIF"
        depth = 0
        pos = start
        while True:
            m = cls.BLOCK_TOKEN_RE.search(text, pos)
            if not m:
                return None, len(text)
            tok = m.group(1)
            if tok.startswith(("FOR", "IF")):
                depth += 1
            else:
                if depth == 0:
                    if tok == want:
                        return text[start : m.start()], m.end()
                    pos = m.end()
                    continue
                depth -= 1
            pos = m.end()

    @classmethod
    def _render_recursive(
        cls,
        text: str,
        sctx: Dict[str, str],
        dctx: Dict[str, Any],
        env: Dict[str, Any],
    ) -> str:
        out: List[str] = []
        i, n = 0, len(text)
        while i < n:
            j = text.find("@@", i)
            if j < 0:
                out.append(text[i:])
                break
            out.append(text[i:j])
            rest = text[j:]

            fm = cls.FOR_RE.match(rest)
            if fm:
                var_name, list_key = fm.group(1), fm.group(2)
                body, end = cls._find_block_end(text, j + fm.end(), "FOR")
                if body is None:
                    out.append(rest[: fm.end()])
                    i = j + fm.end()
                    continue
                for item in (dctx.get(list_key) or []):
                    sub_env = dict(env)
                    sub_env[var_name] = item
                    out.append(cls._render_recursive(body, sctx, dctx, sub_env))
                i = end
                continue

            im = cls.IF_RE.match(rest) or cls.IFNOT_RE.match(rest)
            if im:
                neg = cls.IFNOT_RE.match(rest) is not None
                cond_key = im.group(1)
                body, end = cls._find_block_end(text, j + im.end(), "IF")
                if body is None:
                    out.append(rest[: im.end()])
                    i = j + im.end()
                    continue
                if "." in cond_key:
                    base_k, attr_k = cond_key.split(".", 1)
                    obj_v = env.get(base_k)
                    raw_val = obj_v.get(attr_k) if isinstance(obj_v, dict) else None
                else:
                    raw_val = env.get(cond_key, sctx.get(cond_key, dctx.get(cond_key)))
                cond_val = cls._truthy(raw_val)
                if neg:
                    cond_val = not cond_val
                if cond_val:
                    out.append(cls._render_recursive(body, sctx, dctx, env))
                i = end
                continue

            em = cls.ENDFOR_RE.match(rest) or cls.ENDIF_RE.match(rest)
            if em:
                out.append(rest[: em.end()])
                i = j + em.end()
                continue

            vm = cls.VAR_RE.match(rest)
            if vm:
                name, attr = vm.group(1), vm.group(2)
                val: Any = None
                found = False
                if attr:
                    obj = env.get(name)
                    if isinstance(obj, dict) and attr in obj:
                        val, found = obj[attr], True
                else:
                    if name in env and not isinstance(env[name], (dict, list)):
                        val, found = env[name], True
                    elif name in sctx:
                        val, found = sctx[name], True
                    elif name in dctx and not isinstance(dctx[name], (dict, list)):
                        val, found = dctx[name], True
                out.append(str(val) if found else rest[: vm.end()])
                i = j + vm.end()
                continue

            out.append("@@")
            i = j + 2
        return "".join(out)

    @classmethod
    def render_text(
        cls,
        template_text: str,
        context: Dict[str, str],
        src_path: pathlib.Path,
        data_context: Optional[Dict[str, Any]] = None,
    ) -> str:
        rendered = cls._render_recursive(template_text, context, data_context or {}, {})
        unresolved = sorted(set(cls.LEFTOVER_RE.findall(rendered)))
        if unresolved:
            raise RuntimeError(
                f"Unresolved template placeholder(s) in '{src_path}': {', '.join(unresolved)}"
            )
        return rendered

    @classmethod
    def render_tree(
        cls,
        template_dir: pathlib.Path,
        out_dir: pathlib.Path,
        context: Dict[str, str],
        data_context: Optional[Dict[str, Any]] = None,
    ) -> List[pathlib.Path]:
        if not template_dir.is_dir():
            raise FileNotFoundError(f"Template directory not found: '{template_dir}'")

        tpl_files = sorted(template_dir.rglob("*.tpl"))
        if not tpl_files:
            raise RuntimeError(f"No '*.tpl' files found under '{template_dir}'")

        generated_files: List[pathlib.Path] = []
        for tpl_path in tpl_files:
            rel_tpl = tpl_path.relative_to(template_dir)
            out_rel = rel_tpl.with_name(rel_tpl.name[:-4])
            target_path = out_dir / out_rel
            target_path.parent.mkdir(parents=True, exist_ok=True)

            raw_tpl = tpl_path.read_text(encoding="utf-8")
            rendered = cls.render_text(raw_tpl, context, tpl_path, data_context)
            target_path.write_text(rendered, encoding="utf-8", newline="\n")
            generated_files.append(target_path)

        return generated_files


# ==============================================================================
# CLI Entry Point
# ==============================================================================

def parse_cli_args(argv: Optional[List[str]] = None) -> argparse.Namespace:
    script_dir = pathlib.Path(__file__).resolve().parent
    parser = argparse.ArgumentParser(
        prog="gen_sv_ut.py",
        description="Generate a pure SystemVerilog (non-UVM) module-level UT environment from RTL.",
    )
    parser.add_argument("-f", "--dut_file", default=None, help="Path to top-level Verilog/SV DUT file (required unless --gui reopens an existing -o dir).")
    parser.add_argument("-m", "--top_module", default=None, help="Name of top-level DUT module (required unless --gui reopens an existing -o dir).")
    parser.add_argument("-o", "--out_dir", default=None, help="Output UT directory (default: ./ut_<top_module>).")
    parser.add_argument(
        "--force",
        action="store_true",
        default=False,
        help="Force overwrite if the target output directory already exists.",
    )
    parser.add_argument(
        "-t", "--template_dir",
        default=str(script_dir / "templates"),
        help="Template root directory (default: <script_dir>/templates).",
    )
    parser.add_argument("--clk", default=None, help="Override clock signal name.")
    parser.add_argument("--rst", default=None, help="Override reset signal name.")
    parser.add_argument("--rst_pol", choices=["high", "low"], default=None, help="Override reset active polarity.")
    parser.add_argument("--gui", action="store_true", default=False, help="Open the tkinter GUI after generation; with only -o <dir> (no -f/-m) reopen the GUI of an existing UT dir.")
    parser.add_argument("-I", dest="includes", action="append", default=[], help="RTL include search directory (repeatable).")
    parser.add_argument("-D", dest="defines", action="append", default=[], help="Preprocessor macro NAME[=VALUE] (repeatable).")
    for role, direction in flow.ROLES.items():
        parser.add_argument('--'+role.replace('_','-'), help=f'Scalar DUT {direction} for {role}')
    return parser.parse_args(argv)


def _collect_todo_checklist(
    out_dir: pathlib.Path, generated: List[pathlib.Path]
) -> Tuple[List[str], List[str]]:
    must_entries: List[str] = []
    opt_entries: List[str] = []
    # Capture any bracket level tag, e.g. [必改], [必改-多拍], [可选], [用户修改];
    # supports both SV/filelist `//` and Makefile `#` comments.
    # A tag containing "必改" routes to MUST-DO, everything else to OPTIONAL.
    todo_re = re.compile(r"(?://|#)\s*TODO\s*\[([^\]]+)\]\s*[:：]\s*(.*)$")
    for fpath in generated:
        if fpath.suffix not in (".sv", ".f") and fpath.name != "Makefile":
            continue
        lines = fpath.read_text(encoding="utf-8", errors="ignore").splitlines()
        rel = fpath.relative_to(out_dir).as_posix()
        for lineno, line in enumerate(lines, start=1):
            m = todo_re.search(line)
            if m:
                lvl, desc = m.group(1), m.group(2).strip()
                item = f"  - {rel}:{lineno} -> [{lvl}] {desc}"
                if "必改" in lvl:
                    must_entries.append(item)
                else:
                    opt_entries.append(item)
    return must_entries, opt_entries


def _launch_gui(out_dir, dut_info) -> int:
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
    from gui import launch_gui
    return launch_gui(out_dir, dut_info)


def main(argv: Optional[List[str]] = None) -> int:
    args = parse_cli_args(argv)
    if args.gui and not args.dut_file and not args.top_module:
        if not args.out_dir:
            print("[ERROR] --gui without -f/-m requires -o <existing UT dir>.", file=sys.stderr)
            return 1
        return _launch_gui(args.out_dir, None)
    if not args.dut_file or not args.top_module:
        print("[ERROR] -f/--dut_file and -m/--top_module are required (unless --gui -o <existing dir>).", file=sys.stderr)
        return 1
    dut_path = pathlib.Path(args.dut_file)
    if not dut_path.is_file():
        print(f"[ERROR] DUT file does not exist: '{dut_path}'", file=sys.stderr)
        return 1

    inc_dirs = [pathlib.Path(p) for p in args.includes]
    for d in inc_dirs:
        if not d.is_dir():
            print(f"[ERROR] Include directory does not exist: '{d}'", file=sys.stderr)
            return 1

    out_dir = pathlib.Path(args.out_dir) if args.out_dir else pathlib.Path(f"./ut_{args.top_module}")
    if out_dir.exists() and not args.force:
        print(
            f"[ERROR] Output directory already exists: '{out_dir}'. "
            f"Pass --force to overwrite.",
            file=sys.stderr,
        )
        return 1
    tpl_dir = pathlib.Path(args.template_dir)

    try:
        dut_info = SvRtlParser.parse_file(
            dut_file=dut_path,
            top_module=args.top_module,
            clk_override=args.clk,
            rst_override=args.rst,
            rst_pol_override=args.rst_pol,
            include_dirs=inc_dirs,
            defines=args.defines,
        )
        dut_info.flow = {k:vars(args)[k] for k in flow.ROLES if vars(args)[k]}
        context, data_context = UtContextBuilder.build(dut_info)
        generated = TemplateEngine.render_tree(
            template_dir=tpl_dir,
            out_dir=out_dir,
            context=context,
            data_context=data_context,
        )
    except Exception as exc:
        print(f"[ERROR] Failed to generate UT environment: {exc}", file=sys.stderr)
        return 1

    must_todos, opt_todos = _collect_todo_checklist(out_dir, generated)

    print("=" * 72)
    print(f"[INFO] Successfully generated pure-SV UT environment for '{dut_info.module_name}'")
    print(f"[INFO] Output directory : {out_dir.resolve()}")
    print(f"[INFO] Clock signal     : {dut_info.clk_name} (in_dut={dut_info.has_clk_port})")
    print(
        f"[INFO] Reset signal     : {dut_info.rst_name} "
        f"(active-{dut_info.rst_pol}, {context['RST_ACTIVE_EDGE']}, in_dut={dut_info.has_rst_port})"
    )
    print(
        f"[INFO] Parsed summary   : {len(dut_info.params)} param(s), "
        f"{len(dut_info.ports)} port(s), {len(generated)} file(s) generated."
    )
    if must_todos:
        print("-" * 72)
        print(f"[MUST-DO 必改项 ({len(must_todos)})] 请优先核对并填充以下核心协议与算法位置:")
        for entry in must_todos:
            print(entry)
    if opt_todos:
        print("-" * 72)
        print(f"[OPTIONAL 可选项 ({len(opt_todos)})] 按需扩展的高级钩子:")
        for entry in opt_todos:
            print(entry)
    print("=" * 72)
    if args.gui:
        return _launch_gui(out_dir, dut_info)
    return 0


if __name__ == "__main__":
    sys.exit(main())
