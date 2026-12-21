# -*- coding: utf-8 -*-
"""Reverse-sync manually edited UT SystemVerilog files back into GUI config (pure stdlib)."""

import copy
from dataclasses import dataclass
import hashlib
import pathlib
import re
import textwrap
import time
from typing import Any, Dict, List, Optional, Set, Tuple

from core.output import read_legacy_config, require_legacy_config
from . import patcher as P

SYNC_VERSION = 4

_COMMENT_OR_STR_RE = re.compile(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/', re.S)

_SV_KEYWORDS = frozenset({
    "return", "new", "void", "bit", "logic", "reg", "wire", "int", "integer",
    "string", "byte", "shortint", "longint", "real", "realtime", "time",
    "class", "virtual", "static", "automatic", "local", "protected", "rand",
    "function", "task", "begin", "end", "if", "else", "for", "foreach",
    "while", "do", "case", "super", "this", "null", "typedef", "import",
    "ref", "input", "output", "inout", "const", "parameter", "localparam",
    "extends", "implements", "endclass", "endfunction", "endtask",
})

_BUILTIN_RM_CLASSES = frozenset({"dut_rm_base", "dut_rm_comb", "dut_rm_pipe", "dut_rm_multicycle"})
_BUILTIN_RM_TO_TYPE = {
    "dut_rm_comb": "comb",
    "dut_rm_pipe": "pipe",
    "dut_rm_multicycle": "multicycle",
}


@dataclass
class ClassDef:
    name: str
    parent: Optional[str]
    body_raw: str
    body_masked: str
    rel_path: str
    registered_name: Optional[str] = None
    has_tc_mark: bool = False
    parent_param: Optional[int] = None


# ------------------------------------------------------------------ low-level helpers
_mask_comments = P._mask_sv_comments


def _strip_comments(text: str) -> str:
    """Strip // and /* */ comments while preserving string literals and line count."""
    def _repl(m: re.Match) -> str:
        s = m.group(0)
        return s if s.startswith('"') else "\n" * s.count("\n")
    return _COMMENT_OR_STR_RE.sub(_repl, text)


def _sha256_text(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def _read_norm(path: pathlib.Path) -> Optional[str]:
    if not path.is_file():
        return None
    try:
        return path.read_text(encoding="utf-8").replace("\r\n", "\n")
    except (OSError, UnicodeDecodeError):
        return None


_extract_balanced = P._extract_balanced_pair


def _strip_hash_params(text: str) -> str:
    """Remove `#(...)` parameter specialization clauses cleanly (respecting nested parens & strings)."""
    out: List[str] = []
    i, n = 0, len(text)
    while i < n:
        if text[i] == "#":
            j = i + 1
            while j < n and text[j].isspace():
                j += 1
            if j < n and text[j] == "(":
                _, end_idx = _extract_balanced(text, j, "(", ")")
                if end_idx >= 0:
                    out.append(" ")
                    i = end_idx + 1
                    continue
        out.append(text[i])
        i += 1
    return "".join(out)


_split_top_str = P._split_top


def _strip_outer_parens(expr: str) -> str:
    """Strip a single balanced outer (...) pair if it wraps the entire expression."""
    s = expr.strip()
    if not (s.startswith("(") and s.endswith(")")):
        return s
    inner, end = _extract_balanced(s, 0, "(", ")")
    if inner is not None and end == len(s) - 1:
        return inner.strip()
    return s


def _unprefix_signals(expr: str, names, prefix: str) -> str:
    """Remove `prefix` immediately preceding known bare signal names."""
    name_set = set(names)
    pat = re.compile(r"(?<![\w.$`])" + re.escape(prefix) + r"([A-Za-z_][\w$]*)")

    def _repl(m: re.Match) -> str:
        sig = m.group(1)
        return sig if sig in name_set else m.group(0)

    return pat.sub(_repl, expr)


_extract_func_span = P._find_method_span


def _extract_func_body(clean_text: str, name: str) -> Optional[str]:
    span = _extract_func_span(clean_text, name)
    return span[2] if span else None


def _slice_with_leading_comments(raw_text: str, start: int, end: int) -> str:
    """Slice raw_text[start:end] while including contiguous immediately preceding `//` comment lines."""
    prefix = raw_text[:start]
    lines = prefix.splitlines(keepends=True)
    take = 0
    for ln in reversed(lines):
        if re.match(r"^[ \t]*//", ln):
            take += len(ln)
        else:
            break
    return raw_text[start - take: end]


# ------------------------------------------------------------------ dut_protocol.sv parsers
def _parse_lat_expr(raw: str) -> str:
    s = raw.strip()
    if s.startswith("'{"):
        inner, _ = _extract_balanced(s, 1, "{", "}")
        if inner is not None:
            nums = [t.strip() for t in _split_top_str(inner, ",") if t.strip()]
            return " ".join(nums) if nums else "0"
    elif s.startswith("{"):
        inner, _ = _extract_balanced(s, 0, "{", "}")
        if inner is not None:
            nums = [t.strip() for t in _split_top_str(inner, ",") if t.strip()]
            return " ".join(nums) if nums else "0"
    return " ".join(s.replace(",", " ").split()) or "0"


def _parse_instr_struct(raw_item: str) -> Optional[Dict[str, str]]:
    s = raw_item.strip()
    if not s:
        return None
    brace_idx = s.find("{")
    if brace_idx < 0:
        return None
    inner, _ = _extract_balanced(s, brace_idx, "{", "}")
    if inner is None:
        return None
    fields = [f for f in _split_top_str(inner, ",") if f]
    if not fields:
        return None

    named: Dict[str, str] = {}
    for f in fields:
        kv = _split_top_str(f, ":")
        if len(kv) == 2 and re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", kv[0]):
            named[kv[0]] = kv[1]

    if named:
        raw_name = named.get("name", "")
        raw_beats = named.get("in_beats", "1")
        raw_lat = named.get("out_lat", "'{0}")
    elif len(fields) >= 2:
        raw_name = fields[0]
        raw_beats = fields[1]
        raw_lat = fields[2] if len(fields) >= 3 else "'{0}"
    else:
        return None

    m_name = re.match(r'^"([^"]+)"$', raw_name.strip())
    if not m_name:
        return None
    return {
        "name": m_name.group(1),
        "beats": " ".join(raw_beats.split()),
        "lat": _parse_lat_expr(raw_lat),
        "cond": "",
    }


def parse_instruction_table(clean_proto: str) -> Optional[List[Dict[str, str]]]:
    """Parse get_instruction_table() into list of {name, beats, lat, cond}, or None if unparseable."""
    body = _extract_func_body(clean_proto, "get_instruction_table")
    if body is None:
        return None

    items: List[Dict[str, str]] = []
    matched_any = False

    m_assign = re.search(r"\btbl\s*=\s*'\{", body)
    if m_assign:
        matched_any = True
        outer, _ = _extract_balanced(body, m_assign.end() - 1, "{", "}")
        if outer is None:
            return None
        for entry in _split_top_str(outer, ","):
            if not entry:
                continue
            parsed = _parse_instr_struct(entry)
            if parsed is None:
                return None
            items.append(parsed)

    for m_pb in re.finditer(r"\btbl\.push_back\s*\(", body):
        matched_any = True
        arg, _ = _extract_balanced(body, m_pb.end() - 1, "(", ")")
        if arg is None:
            return None
        parsed = _parse_instr_struct(arg)
        if parsed is None:
            return None
        items.append(parsed)

    if not matched_any and re.search(r"\btbl\.delete\s*\(\s*\)\s*;", body):
        return []

    return items if matched_any else None


def parse_kind_head(clean_proto: str, in_names: List[str]) -> Tuple[Optional[Dict[str, str]], Optional[str]]:
    """Parse is_kind_head(). Returns (per_kind_cond_map, fallback_single_cond_or_None)."""
    body = _extract_func_body(clean_proto, "is_kind_head")
    if body is None:
        return None, None

    beat_sigs = list(in_names)
    for n in in_names:
        beat_sigs += [n + "_drv", n + "_oe"]

    def _clean_cond(raw_expr: str, keep_beat_valid: bool = False) -> str:
        norm = " ".join(raw_expr.split())
        if norm == "beat.beat_valid":
            return "beat.beat_valid" if keep_beat_valid else ""
        unwrapped = _strip_outer_parens(norm)
        if unwrapped == "beat.beat_valid":
            return "beat.beat_valid" if keep_beat_valid else ""
        return _unprefix_signals(unwrapped, beat_sigs, "beat.")

    conds: Dict[str, str] = {}

    m_case = re.search(r"\bcase\s*\(\s*kind\s*\)(.*?)\bendcase\b", body, re.S)
    if m_case:
        case_body = m_case.group(1)
        arm_re = re.compile(
            r'((?:"[^"]*"\s*,\s*)*"[^"]*")\s*:\s*(?:begin\b\s*)?(?:return\s+|is_kind_head\s*=\s*)([^;]+);(?:\s*end\b)?',
            re.S,
        )
        for m in arm_re.finditer(case_body):
            labels = re.findall(r'"([^"]*)"', m.group(1))
            expr = _clean_cond(m.group(2))
            for lbl in labels:
                conds[lbl] = expr
        fallback = None
        m_def = re.search(
            r"\bdefault\s*:\s*(?:begin\b\s*)?(?:return\s+|is_kind_head\s*=\s*)([^;]+);",
            case_body, re.S,
        )
        if m_def:
            raw_def = " ".join(m_def.group(1).split())
            if raw_def not in ("1'b0", "0", "'0"):
                fallback = _clean_cond(raw_def, keep_beat_valid=True)
        return conds, fallback

    if_re = re.compile(
        r'\bif\s*\(\s*(?:kind\s*===?\s*"([^"]+)"|"([^"]+)"\s*===?\s*kind)\s*\)\s*'
        r'(?:begin\b\s*)?(?:return\s+|is_kind_head\s*=\s*)([^;]+);',
        re.S,
    )
    if_matches = list(if_re.finditer(body))
    if if_matches:
        for m in if_matches:
            lbl = m.group(1) or m.group(2)
            conds[lbl] = _clean_cond(m.group(3))
        fallback = None
        tail = body[if_matches[-1].end():]
        m_else = re.search(
            r"\b(?:else\s+)?(?:begin\b\s*)?(?:return\s+|is_kind_head\s*=\s*)([^;]+);",
            tail, re.S,
        )
        if m_else:
            raw_else = " ".join(m_else.group(1).split())
            if raw_else not in ("1'b0", "0", "'0"):
                fallback = _clean_cond(raw_else, keep_beat_valid=True)
        return conds, fallback

    m_ret = re.search(r"\b(?:return\s+|is_kind_head\s*=\s*)([^;]+);", body, re.S)
    if m_ret:
        raw = " ".join(m_ret.group(1).split())
        if raw in ("1'b0", "0", "'0"):
            return {}, None
        return {}, _clean_cond(raw, keep_beat_valid=True)

    return None, None


def parse_in_handshake(clean_proto: str, all_names: List[str]) -> Optional[str]:
    """Parse is_in_handshake() and return GUI `in_cond` expression, or None if unparseable."""
    body = _extract_func_body(clean_proto, "is_in_handshake")
    if body is None:
        return None
    m_ret = re.search(r"\b(?:return\s+|is_in_handshake\s*=\s*)([^;]+);", body, re.S)
    if not m_ret:
        return None
    expr = _strip_outer_parens(" ".join(m_ret.group(1).split()))
    parts = [p for p in _split_top_str(expr, "&&") if p]
    slot_re = re.compile(r"^vif\.mon_cb\.ut_slot_active(?:\s*===?\s*1'b1)?$")
    kept: List[str] = []
    for p in parts:
        p_un = _strip_outer_parens(p)
        if slot_re.match(p_un):
            continue
        kept.append(p)
    if not kept:
        return ""
    if len(kept) == 1:
        res = _strip_outer_parens(kept[0])
    else:
        res = " && ".join(kept)
    return _unprefix_signals(res, all_names, "vif.mon_cb.")


def parse_protocol_file(
    text: str, in_names: List[str], all_names: List[str]
) -> Tuple[Optional[List[Dict[str, str]]], Optional[str]]:
    """Parse dut_protocol.sv into (instrs_or_None, in_cond_or_None)."""
    clean = _strip_comments(text)
    instrs = parse_instruction_table(clean)
    head_map, single_cond = parse_kind_head(clean, in_names)
    in_cond = parse_in_handshake(clean, all_names)

    if instrs is not None:
        is_default_tbl = (
            len(instrs) == 1
            and instrs[0]["name"] == "default"
            and instrs[0]["beats"] == "0"
            and instrs[0]["lat"] == "0"
        )
        if is_default_tbl:
            def_cond = None
            if head_map is not None and "default" in head_map:
                def_cond = head_map["default"]
            elif single_cond is not None:
                def_cond = single_cond
            if def_cond in (None,'kind == "default" && beat.beat_valid','kind == "default" && beat_valid'):
                instrs = []
            else:
                instrs[0]["cond"] = def_cond
        else:
            for row in instrs:
                if head_map is not None and row["name"] in head_map:
                    row["cond"] = head_map[row["name"]]
                elif single_cond is not None:
                    row["cond"] = single_cond
    return instrs, in_cond


# ------------------------------------------------------------------ dut_txn.sv parser
def parse_stim_block(text: str, in_sigs: List[str]) -> Optional[List[Dict[str, str]]]:
    """Parse all GUI-representable stimulus constraints from dut_txn.sv (managed block and manual constraints)."""
    return P.scan_txn_stim(text, in_sigs)


# ------------------------------------------------------------------ SV class index & inheritance resolution
def parse_classes_in_text(rel_path: str, raw_text: str) -> List[ClassDef]:
    """Parse all top-level SV `class ... endclass` definitions in one file."""
    masked = _mask_comments(raw_text)
    has_tc_mark = P.TC_MARK in raw_text
    out: List[ClassDef] = []
    cls_re = re.compile(
        r"^[ \t]*(?:virtual\s+)?class\s+(?:(?:automatic|static)\s+)?([A-Za-z_][A-Za-z0-9_]*)\b",
        re.M,
    )
    end_re = re.compile(r"^[ \t]*endclass\b[^\n]*", re.M)
    n = len(masked)
    pos = 0
    while pos < n:
        m = cls_re.search(masked, pos)
        if not m:
            break
        name = m.group(1)
        # Find header-terminating `;` at paren depth 0
        i = m.end()
        depth = 0
        in_str = False
        semi = -1
        while i < n:
            ch = masked[i]
            if in_str:
                if ch == "\\" and i + 1 < n:
                    i += 2
                    continue
                if ch == '"':
                    in_str = False
            else:
                if ch == '"':
                    in_str = True
                elif ch == "(":
                    depth += 1
                elif ch == ")":
                    depth = max(0, depth - 1)
                elif ch == ";" and depth == 0:
                    semi = i
                    break
            i += 1
        if semi < 0:
            break
        hdr_raw = masked[m.end(): semi]
        hdr_no_params = _strip_hash_params(hdr_raw)
        m_ext = re.search(r"\bextends\s+(?:[A-Za-z_][A-Za-z0-9_]*::)*([A-Za-z_][A-Za-z0-9_]*)\b", hdr_no_params)
        parent = m_ext.group(1) if m_ext else None
        parent_param: Optional[int] = None
        if parent:
            m_pp = re.search(
                r"\bextends\s+(?:[A-Za-z_][A-Za-z0-9_]*::)*" + re.escape(parent) + r"\s*#\s*\(\s*(\d+)\b",
                hdr_raw,
            )
            if m_pp:
                parent_param = int(m_pp.group(1))

        m_end = end_re.search(masked, semi + 1)
        if not m_end:
            break
        body_start = semi + 1
        if body_start < m_end.start() and raw_text[body_start] == "\n":
            body_start += 1
        body_end = m_end.start()
        body_raw = raw_text[body_start: body_end]
        body_masked = masked[body_start: body_end]

        m_reg = re.search(r"`DUT_REGISTER_TEST\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)", body_masked)
        reg_name = m_reg.group(1) if m_reg else None
        out.append(ClassDef(
            name=name, parent=parent, body_raw=body_raw, body_masked=body_masked,
            rel_path=rel_path, registered_name=reg_name, has_tc_mark=has_tc_mark,
            parent_param=parent_param,
        ))
        pos = m_end.end()
    return out


def build_class_index(
    out_dir: pathlib.Path, preloaded: Optional[Dict[str, str]] = None, *, hashes=None, cache=None
) -> Tuple[Dict[str, ClassDef], Dict[str, str]]:
    """Scan tb/env and tb/tests sources and headers -> ({class_name: ClassDef}, {rel_path: sha256})."""
    out = pathlib.Path(out_dir)
    classes: Dict[str, ClassDef] = {}
    file_hashes: Dict[str, str] = {}
    cache = {} if cache is None else cache
    files = _iter_sv_files(out) if hashes is None else ((rel, out/rel) for rel in hashes)
    for rel, fp in files:
        digest = hashes.get(rel) if hashes is not None else None
        if rel not in cache or not digest or cache[rel][0] != digest:
            txt = (preloaded or {}).get(rel)
            if txt is None:
                txt = _read_norm(fp)
            if txt is None:
                if hashes is not None:
                    raise OSError(f"无法读取 {rel}")
                continue
            digest = digest or _sha256_text(txt)
            cache[rel] = digest, parse_classes_in_text(rel, txt)
        file_hashes[rel] = digest
        for cdef in cache[rel][1]:
            classes[cdef.name] = cdef
    for rel in cache.keys() - file_hashes.keys():
        del cache[rel]
    return classes, file_hashes


def _find_var_type(
    var_name: str, scopes: List[str], _seen: Optional[Set[str]] = None
) -> Optional[str]:
    """Find declared SV class type of `var_name` across ordered scope strings."""
    seen = set(_seen) if _seen else set()
    if var_name in seen:
        return None
    seen.add(var_name)
    decl_re = re.compile(
        r"(?:^|[;\n])[ \t]*(?:(?:protected|local|static|automatic|rand)\s+)*"
        r"(?:\w+\s*::\s*)*([A-Za-z_][A-Za-z0-9_]*)\s+"
        r"(?:[A-Za-z_][A-Za-z0-9_]*\s*(?:=\s*[^,;]+)?,\s*)*"
        + re.escape(var_name)
        + r"\b\s*(?:=|;|,)",
        re.M,
    )
    assign_re = re.compile(
        r"\b" + re.escape(var_name) + r"\s*=\s*(?:this\.)?([A-Za-z_][A-Za-z0-9_]*)\s*;",
    )
    for scope in scopes:
        clean = _strip_hash_params(scope)
        m = decl_re.search(clean)
        if m:
            typ = m.group(1)
            if typ not in _SV_KEYWORDS:
                # If declared polymorphically as dut_rm_base, check for `var = sub_var;`
                if typ == "dut_rm_base":
                    ma = next((m for scope in scopes if (m := assign_re.search(scope))), None)
                    if ma and ma.group(1) not in seen:
                        sub_t = _find_var_type(ma.group(1), scopes, seen)
                        if sub_t:
                            return sub_t
                return typ
    return None


def _find_method_ret_type(fn_name: str, tc_chain: List[ClassDef]) -> Optional[str]:
    pat = re.compile(
        r"^[ \t]*(?:(?:virtual|static|protected|local)\s+)*function\s+"
        r"(?:automatic\s+)?(?:\w+\s*::\s*)*([A-Za-z_][A-Za-z0-9_]*)\s+" + re.escape(fn_name) + r"\s*\(",
        re.M,
    )
    for cdef in tc_chain:
        clean = _strip_hash_params(cdef.body_masked)
        m = pat.search(clean)
        if m and m.group(1) not in _SV_KEYWORDS:
            body = _extract_func_body(clean, fn_name) or ""
            returned = re.findall(r"\breturn\s+(?:this\s*\.\s*)?(\w+)\s*;", P._mask_strings(body))
            if len(returned) == 1:
                concrete = _find_var_type(returned[0], [body, clean])
                if concrete:
                    return concrete
            return m.group(1)
    return None


def _extract_new_param(body_masked: str, var_name: Optional[str] = None) -> Optional[int]:
    """Try to extract an integer 2nd argument from `super.new(name, N)` or `var = new("...", N)`."""
    if var_name:
        m = re.search(
            r"\b" + re.escape(var_name) + r'\s*=\s*new\s*\(\s*(?:"[^"]*"|[A-Za-z_]\w*)\s*,\s*(\d+)\b',
            body_masked,
        )
        if m:
            return int(m.group(1))
    m_sup = re.search(
        r'\bsuper\.new\s*\(\s*(?:"[^"]*"|[A-Za-z_]\w*)\s*,\s*(\d+)\b',
        body_masked,
    )
    if m_sup:
        return int(m_sup.group(1))
    return None


def _resolve_tc_rm(
    tc_cls: ClassDef, classes: Dict[str, ClassDef]
) -> Tuple[str, Optional[str], Set[str], Dict[str, Any]]:
    """Trace TC inheritance chain to find the active build() env.add_rm() binding and structural metadata."""
    dep_files: Set[str] = set()
    chain: List[ClassDef] = []
    visited: Set[str] = set()
    cur: Optional[ClassDef] = tc_cls
    while cur is not None and cur.name not in visited:
        visited.add(cur.name)
        chain.append(cur)
        dep_files.add(cur.rel_path)
        cur = classes.get(cur.parent) if cur.parent else None

    bindings = []
    for idx, cdef in enumerate(chain):
        body = _extract_func_body(cdef.body_masked, "build")
        if body is None:
            continue
        code = P._mask_strings(body)
        for call in P.ADD_RM.finditer(code):
            bindings.append((idx, body, call))
        if not re.search(r"\bsuper\s*\.\s*build\s*\(", code):
            break

    if len(bindings) > 1:
        # A single GUI cell cannot represent several independent models.
        return "", None, dep_files, dict(rm_inherited_from_tc=False, multi_rm=True,
                                         multi_kind=False, rm_param_hint=None)
    for idx, build_body, m_add in bindings:
        args_str, _ = _extract_balanced(build_body, m_add.end() - 1, "(", ")")
        if args_str is None:
            continue
        args = _split_top_str(args_str, ",")
        if not args:
            continue
        rm_expr = args[0].strip()
        kinds_expr = args[1].strip() if len(args) >= 2 else ""
        if re.fullmatch(r"\w+", kinds_expr):
            assign = re.findall(rf"\b{kinds_expr}\s*=\s*('[^;]+);", build_body[:m_add.start()])
            if len(assign) == 1:
                kinds_expr = assign[0]
        all_kinds = re.findall(r'"([^"]+)"', kinds_expr)
        kind = all_kinds[0] if all_kinds else ""

        rm_expr_clean = re.sub(r"^this\s*\.\s*", "", rm_expr)
        rm_type: Optional[str] = None
        rm_param_hint: Optional[int] = None
        if re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", rm_expr_clean):
            scopes = [build_body[: m_add.start()]] + [c.body_masked for c in chain[idx:]] + [
                c.body_masked for c in chain[:idx]
            ]
            rm_type = _find_var_type(rm_expr_clean, scopes)
            factory = re.search(rf"\b{rm_expr_clean}\s*=\s*(?:this\s*\.\s*)?(\w+)\s*\(",
                                P._mask_strings(scopes[0]))
            if factory and factory[1] not in _SV_KEYWORDS:
                rm_type = _find_method_ret_type(factory[1], chain) or rm_type
            rm_param_hint = _extract_new_param(build_body, rm_expr_clean)
            if rm_param_hint is None and rm_type:
                m_tp = re.search(
                    r"\b" + re.escape(rm_type) + r"\s*#\s*\(\s*(\d+)\b[^;]*\b" + re.escape(rm_expr_clean) + r"\b",
                    build_body[: m_add.start()],
                )
                if m_tp:
                    rm_param_hint = int(m_tp.group(1))
        else:
            # Handle `create_rm()` helper or `my_rm::create(...)`
            m_static = re.match(r"^(?:\w+\s*::\s*)*?(\w+)\s*::\s*(?:type_id\s*::\s*)?\w+\s*\(", _strip_hash_params(rm_expr_clean))
            m_call = re.match(r"^([A-Za-z_][A-Za-z0-9_]*)\s*\(", rm_expr_clean)
            if m_static and m_static.group(1) not in _SV_KEYWORDS:
                rm_type = m_static.group(1)
            elif m_call and m_call.group(1) not in _SV_KEYWORDS:
                rm_type = _find_method_ret_type(m_call.group(1), chain)
        info = {
            "rm_inherited_from_tc": idx > 0,
            "multi_rm": False,
            "multi_kind": len(all_kinds) > 1,
            "rm_param_hint": rm_param_hint,
        }
        return kind, rm_type, dep_files, info

    # A missing ancestor cannot establish the default RM binding.
    missing = chain[-1].parent and chain[-1].parent not in classes and chain[-1].parent != "base_test"
    return "", None if missing else "dut_rm_comb", dep_files, {
        "rm_inherited_from_tc": True,
        "multi_rm": False,
        "multi_kind": False,
        "rm_param_hint": 0,
    }


def _resolve_tc_custom(
    tc_cls: ClassDef, classes: Dict[str, ClassDef], in_sigs: List[str]
) -> Tuple[List[Dict[str, str]], Set[str], Dict[str, Any]]:
    """Resolve the effective values at the actual super call, preserving ownership."""
    inputs = set(in_sigs)
    deps, visited = set(), set()
    methods = []
    cur = tc_cls
    complex_body = False
    while cur and cur.name not in visited:
        visited.add(cur.name)
        deps.add(cur.rel_path)
        span = _extract_func_span(cur.body_masked, "customize_txn")
        if span:
            start, end, body = span
            header = cur.body_masked[start:end].split(";", 1)[0]
            arg = re.search(r"\bdut_txn\s+(\w+)\s*\)", header)
            name = arg[1] if arg else "txn"
            call = rf"\s*\(\s*{name}\s*\)"
            actions = []
            # Never turn a conditional assignment into a fixed value.
            for stmt in _split_top_str(body, ";"):
                if not stmt:
                    continue
                if re.fullmatch(r"super\s*\.\s*customize_txn"+call, stmt):
                    if actions:
                        complex_body = True  # cannot reorder on writeback
                    actions.append(None)
                elif re.fullmatch(r"dut_protocol\s*::\s*apply_ctrl_defaults"+call, stmt):
                    if actions:
                        complex_body = True
                else:
                    match = re.fullmatch(rf"{name}\s*\.\s*(\w+)\s*=(?!=)\s*(.+)", stmt, re.S)
                    if match and match[1] in inputs:
                        actions.append((match[1], " ".join(match[2].split())))
                    else:
                        complex_body = True
            methods.append((cur, actions))
            if None not in actions:
                break
        cur = classes.get(cur.parent)

    values = {}
    parent_values = {}
    for owner, actions in reversed(methods):
        parent = values
        if owner is tc_cls:
            parent_values = parent
        values = {}
        for action in actions:
            if action is None:
                values.update(parent)
            else:
                sig, value = action
                values[sig] = (value, owner)
    if methods and methods[0][0] is not tc_cls:
        parent_values = values

    def sources(items):
        return {sig: {"class": cls.name, "file": cls.rel_path} for sig, (_, cls) in items.items()}

    inherited = {sig: v for sig, (v, _) in parent_values.items()}
    info = {
        "complex_custom": complex_body,
        "parent_has_custom": any(owner is not tc_cls for owner, _ in methods),
        "inherited_custom_sigs": list(inherited),
        "inherited_values": inherited,
        "parent_sources": sources(parent_values),
        "custom_sources": sources(values),
    }
    return [{"sig": s, "val": v} for s, (v, _) in values.items()], deps, info


def _rm_builtin_base_and_param(
    rm_type: Optional[str], classes: Dict[str, ClassDef], param_hint: Optional[int] = None
) -> Tuple[Optional[str], int]:
    """Walk RM inheritance chain to find builtin base ('dut_rm_comb'|'dut_rm_pipe'|'dut_rm_multicycle') and N."""
    visited: Set[str] = set()
    cur_name = rm_type
    param_val: Optional[int] = param_hint
    while cur_name and cur_name not in visited:
        visited.add(cur_name)
        if cur_name in _BUILTIN_RM_TO_TYPE:
            return cur_name, int(param_val or 0)
        cdef = classes.get(cur_name)
        if cdef is None:
            break
        if param_val is None and cdef.parent_param is not None:
            param_val = cdef.parent_param
        if param_val is None:
            new_body = _extract_func_body(cdef.body_masked, "new")
            if new_body:
                param_val = _extract_new_param(new_body)
        cur_name = cdef.parent
    return None, int(param_val or 0)


def _is_untouched_builtin_rm_func(fn_body_masked: str) -> bool:
    """True if a built-in dut_rm.sv calc_* body still has only the default `exp_txn = init_exp_from_in(...);`."""
    stmts = [s.strip() for s in fn_body_masked.split(";") if s.strip()]
    if not stmts:
        return True
    if len(stmts) == 1 and re.match(r"^exp_txn\s*=\s*init_exp_from_in\s*\([^)]*\)$", stmts[0]):
        return True
    return False


def _extract_user_rm_class_code(cdef: ClassDef) -> str:
    """Extract user RM class body excluding `function new(...) ... endfunction` (preserving comments & state)."""
    span_new = _extract_func_span(cdef.body_masked, "new")
    if span_new:
        ns, ne, _ = span_new
        # Trim trailing newline after endfunction so we don't leave excess blank lines
        if ne < len(cdef.body_raw) and cdef.body_raw[ne] == "\n":
            ne += 1
        before = cdef.body_raw[:ns].strip("\n")
        after = cdef.body_raw[ne:].strip("\n")
        raw_rm = (before + "\n\n" + after) if (before.strip() and after.strip()) else (before or after)
    else:
        raw_rm = cdef.body_raw
    return textwrap.dedent(raw_rm).strip("\n")


def _resolve_rm_code(
    tc_cls: ClassDef, rm_type: Optional[str], kind: str,
    instr_by_name: Dict[str, Dict[str, Any]], classes: Dict[str, ClassDef],
    rm_param_hint: Optional[int] = None,
) -> Tuple[str, Set[str], Dict[str, Any]]:
    """Trace RM inheritance chain from `rm_type` to find active calc_* implementation & target class metadata."""
    dep_files: Set[str] = set()
    rm_info: Dict[str, Any] = {
        "rm_class": rm_type or "",
        "rm_file": "",
        "rm_def_class": "",
        "rm_base": "",
        "rm_param": 0,
        "rm_fn": "",
    }
    if not rm_type:
        return "", dep_files, rm_info

    rm_base_cls, rm_param = _rm_builtin_base_and_param(rm_type, classes, rm_param_hint)
    rm_base_type = _BUILTIN_RM_TO_TYPE.get(rm_base_cls or "", "")
    rm_info["rm_base"] = rm_base_type
    rm_info["rm_param"] = rm_param

    instr = instr_by_name.get(kind)
    rtype = rm_base_type or P.infer_rm(instr)[0]
    multi_out = bool(instr and len(instr["lat"]) > 1)
    primary_fn = P.rm_func_name(rtype, multi_out)
    # Pipe.run calls calc_pipe_expected even with one beat. Only the default
    # delegator dispatches to the instance's virtual calc_expected.
    candidates = ["calc_pipe_expected", "calc_expected"] if rtype == "pipe" else [primary_fn]
    default_txt = textwrap.dedent(P.default_rm_code(rtype, kind or "-", multi_out)).strip()

    chain = []
    cur_name = rm_type
    visited = set()
    while cur_name in classes and cur_name not in visited:
        visited.add(cur_name)
        cdef = classes[cur_name]
        chain.append(cdef)
        dep_files.add(cdef.rel_path)
        cur_name = cdef.parent

    for matched_fn in candidates:
        for cdef in chain:
            matched_span = _extract_func_span(cdef.body_masked, matched_fn)
            if not matched_span:
                continue
            if (matched_fn == "calc_pipe_expected" and cdef.name == "dut_rm_pipe"
                    and re.fullmatch(r"\s*calc_expected\s*\(\s*in_txn\s*,\s*exp_txn\s*\)\s*;\s*",
                                     matched_span[2])):
                continue
            rm_info["rm_def_class"] = cdef.name
            rm_info["rm_file"] = cdef.rel_path
            rm_info["rm_fn"] = matched_fn
            if cdef.name in _BUILTIN_RM_CLASSES:
                if _is_untouched_builtin_rm_func(matched_span[2]):
                    return "", dep_files, rm_info
                raw_fn = _slice_with_leading_comments(cdef.body_raw, matched_span[0], matched_span[1])
                dedented = textwrap.dedent(raw_fn).strip("\n")
            else:
                dedented = _extract_user_rm_class_code(cdef)
            if not dedented.strip() or dedented.strip() == default_txt:
                return "", dep_files, rm_info
            return dedented + "\n", dep_files, rm_info

    # Fallback: record rm_type's own file if found
    c0 = classes.get(rm_type)
    if c0 is not None:
        rm_info["rm_def_class"] = c0.name
        rm_info["rm_file"] = c0.rel_path
        rm_info["rm_fn"] = primary_fn
    return "", dep_files, rm_info


def _is_gui_managed_tc(cdef: ClassDef, reg_count_in_file: Dict[str, int]) -> bool:
    if not cdef.has_tc_mark or not cdef.registered_name:
        return False
    if reg_count_in_file.get(cdef.rel_path, 0) != 1:
        return False
    try:
        _b, tc = P.case_names(cdef.registered_name)
    except P.PatchError:
        return False
    return cdef.registered_name == tc and cdef.rel_path == f"tb/tests/{tc}.sv"


def parse_registered_testcase(
    tc_cls: ClassDef, classes: Dict[str, ClassDef],
    instr_by_name: Dict[str, Dict[str, Any]], in_sigs: List[str],
    existing_name: Optional[str] = None,
    is_gui_managed: bool = False,
) -> Tuple[Dict[str, Any], Set[str]]:
    """Resolve one `DUT_REGISTER_TEST`-registered testcase (including parent TC/RM inheritance & metadata)."""
    reg = tc_cls.registered_name or tc_cls.name
    if is_gui_managed:
        base = reg[3:] if reg.startswith("tc_") else reg
        display_name = existing_name if existing_name else base
    else:
        display_name = reg

    kind, rm_type, tc_deps, tc_info = _resolve_tc_rm(tc_cls, classes)
    custom, cust_deps, cust_info = _resolve_tc_custom(tc_cls, classes, in_sigs)
    rm_code, rm_deps, rm_info = _resolve_rm_code(
        tc_cls, rm_type, kind, instr_by_name, classes, rm_param_hint=tc_info.get("rm_param_hint")
    )

    dep_files = tc_deps | cust_deps | rm_deps
    if is_gui_managed:
        meta: Dict[str, Any] = {"origin": "gui"}
    else:
        meta = {
            "origin": "external",
            "source_file": tc_cls.rel_path,
            "class_name": tc_cls.name,
            "reg_name": reg,
            "parent_class": tc_cls.parent or "",
            "rm_class": rm_info["rm_class"],
            "rm_file": rm_info["rm_file"],
            "rm_def_class": rm_info["rm_def_class"],
            "rm_base": rm_info["rm_base"],
            "rm_param": rm_info["rm_param"],
            "rm_fn": rm_info["rm_fn"],
            "rm_shared": rm_info["rm_def_class"] in _BUILTIN_RM_CLASSES,
            "rm_inherited_from_tc": tc_info["rm_inherited_from_tc"],
            "multi_rm": tc_info["multi_rm"],
            "multi_kind": tc_info["multi_kind"],
            **cust_info,
            "dependencies": sorted(dep_files),
            "snapshot": {
                "name": display_name,
                "kind": kind,
                "custom": copy.deepcopy(custom),
                "rm_code": rm_code,
            },
        }
    return {
        "name": display_name, "kind": kind, "custom": custom, "rm_code": rm_code, "meta": meta,
    }, dep_files


# ------------------------------------------------------------------ hash tracking & sync
_RACY_NS = 2_000_000_000  # 2s window to guard against same-tick mtime collisions


def _iter_sv_files(out_dir: pathlib.Path) -> List[Tuple[str, pathlib.Path]]:
    out = pathlib.Path(out_dir)
    files: List[Tuple[str, pathlib.Path]] = []
    for sub in ("tb/env", "tb/tests"):
        d = out / sub
        if not d.is_dir():
            continue
        for fp in P.sv_files(d):
            files.append((fp.relative_to(out).as_posix(), fp))
    return files


def _file_stat_sig(fp: pathlib.Path) -> Optional[List[int]]:
    try:
        st = fp.stat()
        return [int(st.st_mtime_ns), int(st.st_size)]
    except OSError:
        return None


def snapshot_state(out_dir: pathlib.Path) -> Tuple[Dict[str, str], Dict[str, List[int]]]:
    """Compute (file_hashes, file_stats) for all SV files under tb/env and tb/tests."""
    hashes: Dict[str, str] = {}
    stats: Dict[str, List[int]] = {}
    for rel, fp in _iter_sv_files(out_dir):
        sig = _file_stat_sig(fp)
        txt = _read_norm(fp)
        if txt is not None:
            hashes[rel] = _sha256_text(txt)
            if sig is not None:
                stats[rel] = sig
    return hashes, stats


def snapshot_hashes(out_dir: pathlib.Path, cfg: Optional[Dict[str, Any]] = None) -> Dict[str, str]:
    """Compute SHA-256 hashes of all SV files under tb/env and tb/tests (used for change detection)."""
    hashes, _stats = snapshot_state(out_dir)
    return hashes


def builtin_cases(classes):
    # Template tests are runnable but must never enter the editable cases table.
    return [c.registered_name for c in classes.values()
            if c.rel_path.startswith("tb/tests/") and c.registered_name == "tc_sanity"]


def update_snapshot(out_dir: pathlib.Path, cfg: Dict[str, Any]) -> None:
    """Refresh cfg['file_hashes'], cfg['file_stats'], and cfg['sync_version'] from current disk state."""
    require_legacy_config(cfg)
    read_legacy_config(out_dir)
    hashes, stats = snapshot_state(out_dir)
    cfg["file_hashes"] = hashes
    cfg["file_stats"] = stats
    cfg["sync_version"] = SYNC_VERSION


def _detect_disk_changes(
    out_dir: pathlib.Path, saved_hashes: Dict[str, str], saved_stats: Dict[str, Any]
) -> Tuple[Dict[str, str], Dict[str, List[int]], Set[str], Set[str], Dict[str, str]]:
    """Fast stat-first change detector.

    Returns (cur_hashes, cur_stats, changed_or_added, deleted, loaded_texts).
    Unchanged files outside the 2s racy-mtime window are never opened or read.
    """
    now_ns = time.time_ns()
    cur_hashes: Dict[str, str] = {}
    cur_stats: Dict[str, List[int]] = {}
    changed_or_added: Set[str] = set()
    loaded_texts: Dict[str, str] = {}
    has_saved = bool(saved_hashes)

    for rel, fp in _iter_sv_files(out_dir):
        sig = _file_stat_sig(fp)
        if sig is None:
            continue
        cur_stats[rel] = sig
        prev_hash = saved_hashes.get(rel) if has_saved else None
        prev_stat = saved_stats.get(rel) if isinstance(saved_stats, dict) else None
        if (
            prev_hash is not None
            and isinstance(prev_stat, list)
            and prev_stat == sig
            and abs(now_ns - sig[0]) >= _RACY_NS
        ):
            cur_hashes[rel] = prev_hash
            continue
        txt = _read_norm(fp)
        if txt is None:
            continue
        h = _sha256_text(txt)
        cur_hashes[rel] = h
        if (not has_saved) or prev_hash != h:
            changed_or_added.add(rel)
            loaded_texts[rel] = txt

    deleted = (set(saved_hashes.keys()) - set(cur_hashes.keys())) if has_saved else set()
    return cur_hashes, cur_stats, changed_or_added, deleted, loaded_texts


def _should_sync_legacy(
    fp: pathlib.Path, cfg_mtime: float, sv_has_data: bool, gui_has_data: bool
) -> bool:
    """Fallback sync decision for legacy ut_gui_config.json without file_hashes."""
    if sv_has_data:
        return True
    if gui_has_data:
        try:
            return fp.stat().st_mtime > cfg_mtime
        except OSError:
            return False
    return False


def _case_visible_eq(a: Dict[str, Any], b: Dict[str, Any]) -> bool:
    return (
        (a.get("name") or "") == (b.get("name") or "")
        and (a.get("kind") or "") == (b.get("kind") or "")
        and (a.get("custom") or []) == (b.get("custom") or [])
        and (a.get("rm_code") or "") == (b.get("rm_code") or "")
    )


def _match_existing_case_key(
    c: Dict[str, Any], disk_reg: Dict[str, ClassDef], disk_lower: Dict[str, str]
) -> Optional[str]:
    """Match an existing GUI case dict to a key in `disk_reg` (preserving external names)."""
    meta = c.get("meta") or {}
    if meta.get("origin") == "external":
        reg = (meta.get("reg_name") or c.get("name") or "").strip()
        return reg or None
    raw = (c.get("name") or "").strip()
    if not raw:
        return None
    if raw in disk_reg:
        return raw
    try:
        _b, tc = P.case_names(raw)
        if tc in disk_reg:
            return tc
        if tc.lower() in disk_lower:
            return disk_lower[tc.lower()]
        return tc
    except P.PatchError:
        if raw.lower() in disk_lower:
            return disk_lower[raw.lower()]
        return raw


def sync_from_code(out_dir: pathlib.Path, cfg: Dict[str, Any], *, detected=None, cache=None) -> List[str]:
    """Sync manual edits from UT SV files into cfg['gui'] in place. Returns log messages.

    Fast path: when file_hashes/file_stats show no file content changed (and sync_version is current),
    skips all SV parsing so GUI loads directly from ut_gui_config.json.
    """
    out = pathlib.Path(out_dir)
    require_legacy_config(cfg)
    read_legacy_config(out)
    dut, gui = cfg["dut"], cfg["gui"]
    saved_hashes: Dict[str, str] = dict(cfg.get("file_hashes") or {})
    saved_stats: Dict[str, Any] = dict(cfg.get("file_stats") or {})
    has_saved = bool(saved_hashes)
    schema_current = (cfg.get("sync_version") == SYNC_VERSION and "builtin_cases" in cfg.get("sync_meta", {}))

    cur_hashes, cur_stats, changed_or_added, deleted, loaded_texts = detected or _detect_disk_changes(
        out, saved_hashes, saved_stats
    )

    # Fast exit: nothing added, deleted, or modified and schema metadata is already up to date
    if has_saved and schema_current and not changed_or_added and not deleted:
        cfg["file_stats"] = cur_stats
        return []

    in_sigs, all_sigs = P.signal_names(dut)
    cfg_fp = out / "ut_gui_config.json"
    try:
        cfg_mtime = cfg_fp.stat().st_mtime if cfg_fp.is_file() else 0.0
    except OSError:
        cfg_mtime = 0.0

    sync_meta = cfg.setdefault("sync_meta", {})
    proto_snap = sync_meta.get("proto_snapshot") or {
        "in_cond": gui.get("in_cond", ""),
        "instrs": copy.deepcopy(gui.get("instrs", [])),
    }
    proto_unparsed = dict(sync_meta.get("proto_unparsed") or {})
    msgs: List[str] = []

    # 1. tb/env/dut_protocol.sv -> instrs + in_cond (parse if changed, legacy config, or schema upgrade)
    proto_rel = "tb/env/dut_protocol.sv"
    proto_changed = (not has_saved) or (proto_rel in changed_or_added)
    if proto_changed or not schema_current:
        proto_fp = out / proto_rel
        proto_txt = loaded_texts.get(proto_rel)
        if proto_txt is None:
            proto_txt = _read_norm(proto_fp)
        if proto_txt is not None:
            instrs, in_cond = parse_protocol_file(proto_txt, in_sigs, all_sigs)
            proto_unparsed["instrs"] = (instrs is None)
            proto_unparsed["in_cond"] = (in_cond is None)
            if proto_changed:
                sv_has_proto = bool((instrs and len(instrs) > 0) or (in_cond and in_cond.strip()))
                gui_has_proto = bool(gui.get("instrs") or (gui.get("in_cond") or "").strip())
                if has_saved or _should_sync_legacy(proto_fp, cfg_mtime, sv_has_proto, gui_has_proto):
                    updated_parts: List[str] = []
                    if instrs is not None:
                        if instrs != gui.get("instrs", []):
                            gui["instrs"] = instrs
                            updated_parts.append(f"指令类型表 ({len(instrs)} 条)")
                        proto_snap["instrs"] = copy.deepcopy(instrs)
                    else:
                        proto_snap["instrs"] = copy.deepcopy(gui.get("instrs", []))
                        msgs.append("提示: 未能自动解析 tb/env/dut_protocol.sv 中的 get_instruction_table，保留原指令类型表")
                    if in_cond is not None:
                        if in_cond != (gui.get("in_cond") or ""):
                            gui["in_cond"] = in_cond
                            updated_parts.append("输入采样条件")
                        proto_snap["in_cond"] = in_cond
                    else:
                        proto_snap["in_cond"] = gui.get("in_cond", "")
                        msgs.append("提示: 未能自动解析 tb/env/dut_protocol.sv 中的 is_in_handshake，保留原输入采样条件")
                    if updated_parts:
                        msgs.append(f"已从 {proto_rel} 同步: {', '.join(updated_parts)}")
            else:
                # Schema upgrade with unchanged file on disk: record disk baseline without overwriting unsaved GUI edits
                proto_snap["instrs"] = copy.deepcopy(instrs if instrs is not None else gui.get("instrs", []))
                proto_snap["in_cond"] = in_cond if in_cond is not None else gui.get("in_cond", "")
    sync_meta["proto_snapshot"] = proto_snap
    sync_meta["proto_unparsed"] = proto_unparsed

    # 2. tb/env/dut_txn.sv -> stim (parse if changed, legacy config, or schema upgrade)
    txn_rel = "tb/env/dut_txn.sv"
    txn_changed = (not has_saved) or (txn_rel in changed_or_added)
    if txn_changed or not schema_current:
        txn_fp = out / txn_rel
        txn_txt = loaded_texts.get(txn_rel)
        if txn_txt is None:
            txn_txt = _read_norm(txn_fp)
        if txn_txt is not None:
            stim = parse_stim_block(txn_txt, in_sigs)
            if txn_changed:
                sv_has_stim = stim is not None and len(stim) > 0
                gui_has_stim = bool(gui.get("stim"))
                if has_saved or _should_sync_legacy(txn_fp, cfg_mtime, sv_has_stim, gui_has_stim):
                    if stim is not None:
                        if stim != gui.get("stim", []):
                            gui["stim"] = stim
                            msgs.append(f"已从 {txn_rel} 同步: 激励配置表 ({len(stim)} 条)")
                        sync_meta["stim_snapshot"] = copy.deepcopy(stim)
            elif stim is not None:
                sync_meta["stim_snapshot"] = copy.deepcopy(stim)

    # 3. Registered testcases & RM inheritance (build class index if non-protocol/non-txn SV changed or schema upgrade)
    non_proto_txn_changes = (changed_or_added | deleted) - {proto_rel, txn_rel}
    if (not has_saved) or non_proto_txn_changes or proto_changed or (not schema_current):
        instr_by_name: Dict[str, Dict[str, Any]] = {}
        for r in gui.get("instrs", []):
            try:
                v = P.validate_instrs([r])[0]
                instr_by_name[v["name"]] = v
            except P.PatchError:
                pass

        classes, _idx_hashes = build_class_index(out, preloaded=loaded_texts, hashes=cur_hashes, cache=cache)
        sync_meta["builtin_cases"] = builtin_cases(classes)
        pkg = loaded_texts.get("tb/env/dut_pkg.sv", "")
        if "tb/tests/tc_sanity.sv" in deleted and not pkg:
            pkg = _read_norm(out / "tb/env/dut_pkg.sv") or ""
        if ('tb/tests/tc_sanity.sv' not in cur_hashes and
                re.search(r'^\s*`include\s+"tc_sanity\.sv"', P._mask_sv_comments(pkg), re.M)):
            msgs.append("tb/env/dut_pkg.sv 仍引用已删除的 tc_sanity.sv，请核对 include 后再编译")
        reg_count_in_file: Dict[str, int] = {}
        for cdef in classes.values():
            if cdef.rel_path.startswith("tb/tests/") and cdef.registered_name:
                reg_count_in_file[cdef.rel_path] = reg_count_in_file.get(cdef.rel_path, 0) + 1

        disk_reg: Dict[str, ClassDef] = {}
        disk_lower: Dict[str, str] = {}
        disk_managed: Dict[str, bool] = {}
        for cdef in classes.values():
            if not cdef.rel_path.startswith("tb/tests/"):
                continue
            if not cdef.registered_name:
                continue
            if cdef.registered_name == "tc_sanity":
                continue
            reg_key = cdef.registered_name
            disk_reg[reg_key] = cdef
            disk_lower[reg_key.lower()] = reg_key
            disk_managed[reg_key] = _is_gui_managed_tc(cdef, reg_count_in_file)

        existing_cases: List[Dict[str, Any]] = list(gui.get("cases", []))
        existing_by_tc: Dict[str, Dict[str, Any]] = {}
        ordered_tcs: List[str] = []
        unmapped_drafts: List[Dict[str, Any]] = []
        for c in existing_cases:
            k = _match_existing_case_key(c, disk_reg, disk_lower)
            if k is None or k in existing_by_tc:
                unmapped_drafts.append(c)
            else:
                existing_by_tc[k] = c
                ordered_tcs.append(k)

        new_cases: List[Dict[str, Any]] = []
        seen_tcs: Set[str] = set()
        generated_set = set(cfg.get("generated_tcs") or [])
        synced_tc_names: List[str] = []
        removed_tc_names: List[str] = []
        meta_updated = False

        changed_files = changed_or_added | deleted
        added = changed_or_added - saved_hashes.keys()
        for tc in ordered_tcs:
            seen_tcs.add(tc)
            old_c = existing_by_tc[tc]
            if tc in disk_reg:
                cdef = disk_reg[tc]
                is_gui = disk_managed[tc]
                previous = (old_c.get("meta") or {}).get("dependencies", [])
                if (schema_current and previous and not added and not proto_changed
                        and cdef.rel_path not in changed_files and changed_files.isdisjoint(previous)):
                    new_cases.append(old_c)
                    continue
                parsed, dep_files = parse_registered_testcase(
                    cdef, classes, instr_by_name, in_sigs,
                    existing_name=old_c.get("name"), is_gui_managed=is_gui,
                )
                deps_changed = (not has_saved) or any(
                    (rel in changed_or_added) or (rel in deleted) for rel in dep_files
                )
                if not changed_files.isdisjoint(previous):
                    deps_changed = True
                if deps_changed or ((proto_changed or not schema_current) and not is_gui and not gui.get("draft")):
                    if not _case_visible_eq(parsed, old_c):
                        synced_tc_names.append(tc)
                    if parsed.get("meta") != old_c.get("meta"):
                        meta_updated = True
                    new_cases.append(parsed)
                elif not schema_current:
                    # Schema upgrade with unchanged files: attach fresh disk metadata/snapshot while preserving GUI edits
                    upgraded = copy.deepcopy(old_c)
                    upgraded["meta"] = parsed["meta"]
                    if not is_gui and upgraded.get("name") != parsed["name"]:
                        # Keep external display name aligned with disk snapshot if it was just stripped tc_ prefix
                        raw_old = (upgraded.get("name") or "").strip()
                        if f"tc_{raw_old.lower()}" == parsed["name"].lower():
                            upgraded["name"] = parsed["name"]
                    meta_updated = True
                    new_cases.append(upgraded)
                else:
                    new_cases.append(old_c)
            else:
                old_meta = old_c.get("meta") or {}
                old_rel = old_meta.get("source_file") or f"tb/tests/{tc}.sv"
                was_on_disk = (
                    (has_saved and old_rel in saved_hashes)
                    or (old_meta.get("origin") == "external")
                    or (not has_saved and tc in generated_set)
                )
                if was_on_disk:
                    removed_tc_names.append(tc)
                else:
                    new_cases.append(old_c)

        for tc, cdef in disk_reg.items():
            if tc in seen_tcs:
                continue
            parsed, _dep_files = parse_registered_testcase(
                cdef, classes, instr_by_name, in_sigs, is_gui_managed=disk_managed[tc]
            )
            new_cases.append(parsed)
            synced_tc_names.append(tc)

        new_cases.extend(unmapped_drafts)

        # Compute shared-RM flag across all external cases
        rm_ref_counts: Dict[Tuple[str, str], int] = {}
        for c in new_cases:
            m = c.get("meta") or {}
            if m.get("origin") == "external" and m.get("rm_file") and m.get("rm_def_class"):
                rk = (m["rm_file"], m["rm_def_class"])
                rm_ref_counts[rk] = rm_ref_counts.get(rk, 0) + 1
        for c in new_cases:
            m = c.get("meta") or {}
            if m.get("origin") == "external":
                rk = (m.get("rm_file") or "", m.get("rm_def_class") or "")
                shared = (m.get("rm_def_class") in _BUILTIN_RM_CLASSES) or (rm_ref_counts.get(rk, 0) > 1)
                if m.get("rm_shared") != shared:
                    m["rm_shared"] = shared
                    meta_updated = True

        if synced_tc_names or removed_tc_names or meta_updated:
            gui["cases"] = new_cases
            if synced_tc_names:
                msgs.append(f"已从代码同步用例: {', '.join(synced_tc_names)}")
            if removed_tc_names:
                msgs.append(f"检测到已删除的用例文件并移除: {', '.join(removed_tc_names)}")
            cfg["generated_tcs"] = [tc for tc in disk_reg if disk_managed[tc]]

    cfg["file_hashes"] = cur_hashes
    cfg["file_stats"] = cur_stats
    cfg["sync_version"] = SYNC_VERSION
    return msgs
