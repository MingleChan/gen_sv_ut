# -*- coding: utf-8 -*-
"""Patch GUI configuration into the generated UT sources (pure stdlib, no tkinter)."""

import copy
import json
from core import flow
from core.output import STATE, commit
import pathlib
import re
import textwrap
from typing import Any, Callable, Dict, List, Optional, Set, Tuple

BEGIN_KEY = "// >>> GUI-MANAGED BEGIN"
BEGIN = BEGIN_KEY + " (由 ut_gui 生成, 请勿手工修改此区块)"
END = "// <<< GUI-MANAGED END"
TC_MARK = "// GUI-GENERATED-TESTCASE (ut_gui)"

IDENT_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
CASE_RE = re.compile(r"^[a-z][a-z0-9_]*$")

RANDOM_TYPES = ("fixed", "dist", "inside", "rand")


class PatchError(Exception):
    pass


# ------------------------------------------------------------------ helpers
def _read(p: pathlib.Path) -> str:
    if not p.is_file():
        raise PatchError(f"文件不存在: {p}")
    return p.read_text(encoding="utf-8").replace("\r\n", "\n")


def signal_names(dut: Dict[str, Any]) -> Tuple[List[str], List[str]]:
    """(input signals usable in dut_txn, all signals visible in the interface)."""
    skip = set()
    if dut.get("has_clk_port"):
        skip.add(dut.get("clk_name"))
    if dut.get("has_rst_port"):
        skip.add(dut.get("rst_name"))
    ins, allp = [], []
    for p in dut.get("ports", []):
        if p["name"] in skip:
            continue
        allp.append(p["name"])
        if p["direction"] == "input":
            ins.append(p["name"])
    return ins, allp


def prefix_signals(expr: str, names, prefix: str) -> str:
    """Prefix every bare identifier that is a known signal name (skips `x.y`, literals, $sys)."""
    names = set(names)

    def repl(m):
        return prefix + m.group(0) if m.group(0) in names else m.group(0)

    return re.sub(r"(?<![\w.'$`])[A-Za-z_][\w$]*", repl, expr)


def _split_top(s: str, sep: str = ",") -> List[str]:
    parts, depth, cur = [], 0, ""
    for ch in s:
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
        if ch == sep and depth == 0:
            parts.append(cur)
            cur = ""
        else:
            cur += ch
    parts.append(cur)
    return [p.strip() for p in parts]


def _strip_outer(s: str, o: str, c: str) -> str:
    s = s.strip()
    if s.startswith(o) and s.endswith(c):
        depth = 0
        for i, ch in enumerate(s):
            if ch == o:
                depth += 1
            elif ch == c:
                depth -= 1
                if depth == 0 and i < len(s) - 1:
                    return s
        return s[1:-1].strip()
    return s


def _replace_function(text: str, name: str, new_func: str) -> str:
    pat = re.compile(
        r"^[ \t]*static function\b[^\n]*?\b%s\s*\(.*?^[ \t]*endfunction[^\n]*\n" % re.escape(name),
        re.M | re.S,
    )
    m = pat.search(text)
    if not m:
        raise PatchError(f"未在文件中找到函数 {name}，无法回写")
    return text[: m.start()] + new_func + text[m.end():]


def _patch_marked(text: str, anchor_re: str, lines: List[str], indent: str, after_anchor: bool) -> str:
    """Replace the GUI managed block, or insert it at anchor (after/before the anchor line)."""
    block = indent + BEGIN + "\n" + "".join(f"{indent}{l}\n" if l else "\n" for l in lines) + indent + END + "\n"
    existing = re.compile(
        r"^[ \t]*" + re.escape(BEGIN_KEY) + r"[^\n]*\n.*?^[ \t]*" + re.escape(END) + r"[^\n]*\n", re.M | re.S
    )
    if existing.search(text):
        return existing.sub(lambda m: block, text, count=1)
    if not lines:
        return text
    m = re.search(anchor_re, text, re.M)
    if not m:
        raise PatchError(f"未找到插入锚点: {anchor_re}")
    pos = m.end() if after_anchor else m.start()
    return text[:pos] + block + text[pos:]


# ------------------------------------------------------------------ protocol
DEFAULT_TABLE = (
    "    static function void get_instruction_table(ref instr_cfg_t tbl[$]);\n"
    "        tbl = '{ '{\"default\", 0, '{0}} };  // 单指令默认: N=0 跟随 multicycle 构造拍数, 当拍输出\n"
    "    endfunction\n"
)


def validate_instrs(instrs: List[Dict[str, str]]) -> List[Dict[str, Any]]:
    out, seen = [], set()
    for i, r in enumerate(instrs, 1):
        name = (r.get("name") or "").strip()
        if not name:
            raise PatchError(f"指令类型表第 {i} 行: 指令类型名不能为空")
        if not IDENT_RE.match(name):
            raise PatchError(f"指令类型表第 {i} 行: 名称 '{name}' 只能包含字母/数字/下划线且不能以数字开头")
        if name in seen:
            raise PatchError(f"指令类型表: 名称 '{name}' 重复")
        seen.add(name)
        b = (r.get("beats") or "").strip() or "1"
        if not b.isdigit():
            raise PatchError(f"指令 '{name}': 输入拍数 '{b}' 必须是非负整数")
        lat_s = (r.get("lat") or "").replace(",", " ").split()
        for t in lat_s:
            if not t.isdigit():
                raise PatchError(f"指令 '{name}': 输出延迟 '{t}' 必须是非负整数 (空格分隔)")
        lat = [int(t) for t in lat_s] or [0]
        out.append({"name": name, "beats": int(b), "lat": lat, "cond": (r.get("cond") or "").strip()})
    return out


def gen_instr_table(instrs: List[Dict[str, Any]]) -> str:
    if not instrs:
        return DEFAULT_TABLE
    rows = []
    for r in instrs:
        lat = ", ".join(str(x) for x in r["lat"])
        rows.append("            '{\"%s\", %d, '{%s}}" % (r["name"], r["beats"], lat))
    return (
        "    static function void get_instruction_table(ref instr_cfg_t tbl[$]);\n"
        "        tbl = '{\n"
        + ",\n".join(rows)
        + "\n        };\n    endfunction\n"
    )


def gen_kind_head(instrs: List[Dict[str, Any]], in_names: List[str]) -> str:
    head = "    static function bit is_kind_head(string kind, dut_txn beat);\n"
    if not instrs:
        return head + "        return kind == \"default\" && beat.beat_valid;\n    endfunction\n"
    names = list(in_names)
    for n in in_names:
        names += [n + "_drv", n + "_oe"]
    s = head + "        case (kind)\n"
    for r in instrs:
        cond = " ".join(r["cond"].split())
        if cond:
            expr = "(" + prefix_signals(cond, names, "beat.") + ")"
        else:
            expr = "beat.beat_valid"
        s += f'            "{r["name"]}": return {expr};\n'
    s += "            default: return 1'b0;\n        endcase\n    endfunction\n"
    return s


def gen_in_handshake(cond: str, all_names: List[str]) -> str:
    base = "(vif.mon_cb.ut_slot_active === 1'b1)"
    cond = " ".join((cond or "").split())
    if cond:
        base += " && (" + prefix_signals(cond, all_names, "vif.mon_cb.") + ")"
    return (
        "    static function bit is_in_handshake(dut_vif_t vif);\n"
        f"        return {base};\n"
        "    endfunction\n"
    )


# ------------------------------------------------------------------ dut_txn constraints
def gen_stim_constraints(stim: List[Dict[str, str]], in_sigs: List[str]) -> List[str]:
    lines = []
    seen = set()
    for i, r in enumerate(stim, 1):
        sig = (r.get("sig") or "").strip()
        typ = (r.get("typ") or "").strip()
        val = (r.get("val") or "").strip()
        if not sig:
            raise PatchError(f"激励配置表第 {i} 行: 请选择信号名")
        if sig in seen:
            raise PatchError(f"激励配置表第 {i} 行: 信号 '{sig}' 重复")
        seen.add(sig)
        if sig not in in_sigs:
            raise PatchError(f"激励配置表第 {i} 行: 信号 '{sig}' 不是可激励的输入端口")
        if typ not in RANDOM_TYPES:
            raise PatchError(f"激励配置表第 {i} 行: 请选择随机类型")
        if typ == "rand":
            lines.append(f"// {sig}: rand (不加约束, 完全随机)")
            continue
        if not val:
            raise PatchError(f"激励配置表第 {i} 行 ({sig}/{typ}): 信号值范围不能为空")
        if typ == "fixed":
            lines.append(f"{sig} == {val};")
        elif typ == "inside":
            inner = _strip_outer(_strip_outer(val, "(", ")"), "{", "}")
            if not inner:
                raise PatchError(f"激励配置表第 {i} 行: inside 范围为空")
            lines.append(f"{sig} inside {{{inner}}};")
        else:  # dist
            inner = _strip_outer(val, "(", ")")
            items = []
            for it in _split_top(inner):
                if not it:
                    continue
                if it.startswith("["):
                    j = it.find("]")
                    v, rest = (it[: j + 1], it[j + 1:].strip()) if j >= 0 else ("", "")
                    w = rest[1:].strip() if rest.startswith(":") else ""
                else:
                    k = it.find(":")
                    v, w = (it[:k].strip(), it[k + 1:].strip()) if k >= 0 else ("", "")
                if not v or not w:
                    raise PatchError(f"激励配置表第 {i} 行: dist 项 '{it}' 格式应为 值:权重, 如 (0:10,1:90)")
                items.append(f"{v} := {w}")
            if not items:
                raise PatchError(f"激励配置表第 {i} 行: dist 范围为空")
            lines.append(f"{sig} dist {{ {', '.join(items)} }};")
    return lines


_TXN_COMMENT_OR_STR_RE = re.compile(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/', re.S)


def _mask_sv_comments(text: str) -> str:
    def _repl(m: re.Match) -> str:
        s = m.group(0)
        return s if s.startswith('"') else re.sub(r"[^\n]", " ", s)
    return _TXN_COMMENT_OR_STR_RE.sub(_repl, text)


def _extract_balanced_brace(text: str, open_idx: int) -> Tuple[Optional[str], int]:
    if open_idx < 0 or open_idx >= len(text) or text[open_idx] != "{":
        return None, -1
    depth, in_str, i, n = 0, False, open_idx, len(text)
    while i < n:
        ch = text[i]
        if in_str:
            if ch == "\\" and i + 1 < n:
                i += 2
                continue
            if ch == '"':
                in_str = False
        else:
            if ch == '"':
                in_str = True
            elif ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
                if depth == 0:
                    return text[open_idx + 1: i], i
        i += 1
    return None, -1


def _has_top_level_op(s: str, ops: Tuple[str, ...]) -> bool:
    depth, in_str, i, n = 0, False, 0, len(s)
    while i < n:
        ch = s[i]
        if in_str:
            if ch == "\\" and i + 1 < n:
                i += 2
                continue
            if ch == '"':
                in_str = False
            i += 1
            continue
        if ch == '"':
            in_str = True
            i += 1
            continue
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth = max(0, depth - 1)
        elif depth == 0:
            for op in ops:
                if s[i: i + len(op)] == op:
                    return True
        i += 1
    return False


def parse_simple_stim_stmt(stmt_masked: str, in_set) -> Optional[Dict[str, str]]:
    """Parse one top-level SV constraint statement into {sig, typ, val} if losslessly GUI-representable."""
    s = " ".join(stmt_masked.rstrip().rstrip(";").split())
    if not s:
        return None
    # Soft constraints must stay untouched so write-back never upgrades them to hard constraints
    if re.match(r"^soft\b", s):
        return None
    if _has_top_level_op(s, ("<->", "->", "&&", "||")):
        return None

    m_in = re.match(r"^([A-Za-z_][A-Za-z0-9_]*)\s+inside\s*(\{.*\})$", s)
    if m_in:
        sig, brace_part = m_in.group(1), m_in.group(2)
        if sig in in_set:
            inner, end = _extract_balanced_brace(brace_part, 0)
            if inner is not None and end == len(brace_part) - 1 and inner.strip():
                return {"sig": sig, "typ": "inside", "val": f"({inner.strip()})"}
        return None

    m_dist = re.match(r"^([A-Za-z_][A-Za-z0-9_]*)\s+dist\s*(\{.*\})$", s)
    if m_dist:
        sig, brace_part = m_dist.group(1), m_dist.group(2)
        if sig in in_set:
            inner, end = _extract_balanced_brace(brace_part, 0)
            if inner is not None and end == len(brace_part) - 1:
                pairs: List[str] = []
                for it in _split_top(inner, ","):
                    if not it:
                        continue
                    # Only match `:=` (GUI cannot losslessly represent `:/` range-divided weights)
                    mp = re.match(r"^(.+?)\s*:=\s*(.+)$", it)
                    if not mp:
                        return None
                    pairs.append(f"{mp.group(1).strip()}:{mp.group(2).strip()}")
                if pairs:
                    return {"sig": sig, "typ": "dist", "val": f"({','.join(pairs)})"}
        return None

    cmp_ops = ("===", "!==", "==", "!=", "<=", ">=", "<", ">")
    m_eq = re.match(r"^([A-Za-z_][A-Za-z0-9_]*)\s*==\s*(.+)$", s)
    if m_eq:
        sig, val = m_eq.group(1), m_eq.group(2).strip()
        if sig in in_set and val and not _has_top_level_op(val, cmp_ops):
            return {"sig": sig, "typ": "fixed", "val": val}
    m_rev = re.match(r"^(.+?)\s*==\s*([A-Za-z_][A-Za-z0-9_]*)$", s)
    if m_rev:
        val, sig = m_rev.group(1).strip(), m_rev.group(2)
        if sig in in_set and val and not _has_top_level_op(val, cmp_ops):
            return {"sig": sig, "typ": "fixed", "val": val}
    return None


def _find_constraint_blocks(masked: str) -> List[Tuple[str, int, int]]:
    """Return [(name, body_start, body_end)] for all `constraint <name> { ... }` blocks."""
    out: List[Tuple[str, int, int]] = []
    pat = re.compile(r"\bconstraint\s+([A-Za-z_][A-Za-z0-9_]*)\s*\{")
    pos = 0
    while True:
        m = pat.search(masked, pos)
        if not m:
            break
        brace_idx = m.end() - 1
        inner, end_idx = _extract_balanced_brace(masked, brace_idx)
        if inner is None:
            break
        out.append((m.group(1), brace_idx + 1, end_idx))
        pos = end_idx + 1
    return out


def _iter_constraint_items(
    raw_text: str, masked: str, body_start: int, body_end: int
) -> List[Tuple[str, int, int]]:
    """Return top-level items inside [body_start, body_end): ('rand'|'stmt', abs_start, abs_end)."""
    items: List[Tuple[str, int, int]] = []
    stmt_start = body_start
    brace_d, paren_d, in_str = 0, 0, False
    i = body_start
    while i < body_end:
        ch = masked[i]
        if in_str:
            if ch == "\\" and i + 1 < body_end:
                i += 2
                continue
            if ch == '"':
                in_str = False
            i += 1
            continue
        # Detect top-level `// <sig>: rand` line when no statement has started yet
        if brace_d == 0 and paren_d == 0 and raw_text[i: i + 2] == "//":
            if not masked[stmt_start: i].strip():
                nl = raw_text.find("\n", i, body_end)
                line_end = nl if nl >= 0 else body_end
                if re.match(r"//\s*[A-Za-z_][A-Za-z0-9_]*\s*:\s*rand\b", raw_text[i: line_end]):
                    items.append(("rand", i, line_end))
                    stmt_start = line_end + (1 if nl >= 0 else 0)
                    i = stmt_start
                    continue
        if ch == '"':
            in_str = True
        elif ch in "([":
            paren_d += 1
        elif ch in ")]":
            paren_d = max(0, paren_d - 1)
        elif ch == "{":
            brace_d += 1
        elif ch == "}":
            brace_d = max(0, brace_d - 1)
            if brace_d == 0 and paren_d == 0:
                seg = masked[stmt_start: i + 1].lstrip()
                # Block constraints like `if (...) { ... }`, `else { ... }`, `foreach (...) { ... }`,
                # or `(cond) -> { ... }` terminate on `}` without a trailing `;`.
                if re.match(r"^(?:if|else|foreach)\b", seg) or _has_top_level_op(seg, ("->", "<->")):
                    stmt_start = i + 1
        elif ch == ";" and brace_d == 0 and paren_d == 0:
            items.append(("stmt", stmt_start, i + 1))
            stmt_start = i + 1
        i += 1
    return items


def _managed_block_span(text: str) -> Optional[Tuple[int, int]]:
    managed_pat = re.compile(
        r"^[ \t]*" + re.escape(BEGIN_KEY) + r"[^\n]*\n.*?^[ \t]*" + re.escape(END) + r"[^\n]*\n?",
        re.M | re.S,
    )
    m_mg = managed_pat.search(text)
    return (m_mg.start(), m_mg.end()) if m_mg else None


def _collect_user_custom_stim_items(
    text: str, masked: str, in_sigs: List[str]
) -> Optional[Tuple[List[Tuple[str, int, int, Dict[str, str], bool]], Set[str]]]:
    """Collect parsed simple stim items inside `constraint c_user_custom` only.

    Returns (items, multi_outside_sigs) where each item is (kind, s0, s1, parsed, in_managed),
    or None if `c_user_custom` is missing.
    """
    blocks = [b for b in _find_constraint_blocks(masked) if b[0] == "c_user_custom"]
    if not blocks:
        return None
    mg_span = _managed_block_span(text)
    in_set = set(in_sigs)
    collected: List[Tuple[str, int, int, Dict[str, str], bool]] = []
    outside_counts: Dict[str, int] = {}

    for _cname, bstart, bend in blocks:
        for kind, s0, s1 in _iter_constraint_items(text, masked, bstart, bend):
            tok_s = s0
            if kind == "stmt":
                while tok_s < s1 and masked[tok_s].isspace():
                    tok_s += 1
            in_managed = bool(mg_span and mg_span[0] <= tok_s < mg_span[1])
            parsed: Optional[Dict[str, str]] = None
            if kind == "rand":
                m_r = re.match(r"//\s*([A-Za-z_][A-Za-z0-9_]*)\s*:\s*rand\b", text[s0: s1])
                if m_r and m_r.group(1) in in_set:
                    parsed = {"sig": m_r.group(1), "typ": "rand", "val": ""}
            else:
                parsed = parse_simple_stim_stmt(masked[s0: s1], in_set)
            if parsed is None:
                continue
            collected.append((kind, s0, s1, parsed, in_managed))
            if not in_managed:
                sig = parsed["sig"]
                outside_counts[sig] = outside_counts.get(sig, 0) + 1

    multi_outside = {sig for sig, cnt in outside_counts.items() if cnt > 1}
    return collected, multi_outside


def scan_txn_stim(text: str, in_sigs: List[str]) -> Optional[List[Dict[str, str]]]:
    """Parse losslessly GUI-representable constraints inside `constraint c_user_custom`."""
    masked = _mask_sv_comments(text)
    res = _collect_user_custom_stim_items(text, masked, in_sigs)
    if res is None:
        return None
    collected, multi_outside = res
    rows: List[Dict[str, str]] = []
    idx_by_sig: Dict[str, int] = {}

    def _put(item: Dict[str, str]):
        sig = item["sig"]
        if sig in idx_by_sig:
            rows[idx_by_sig[sig]] = item
        else:
            idx_by_sig[sig] = len(rows)
            rows.append(item)

    for _kind, _s0, _s1, parsed, in_managed in collected:
        if not in_managed and parsed["sig"] in multi_outside:
            continue
        _put(parsed)
    return rows


def strip_simple_stim_outside_managed(text: str, in_sigs: List[str]) -> str:
    """Remove single-per-signal simple constraints outside GUI-MANAGED in `c_user_custom`."""
    masked = _mask_sv_comments(text)
    blocks = [b for b in _find_constraint_blocks(masked) if b[0] == "c_user_custom"]
    res = _collect_user_custom_stim_items(text, masked, in_sigs)
    if not blocks or res is None:
        return text
    collected, multi_outside = res
    # Map each item back to its enclosing c_user_custom (bstart, bend)
    removals: List[Tuple[int, int]] = []
    for kind, s0, s1, parsed, in_managed in collected:
        if in_managed or parsed["sig"] in multi_outside:
            continue
        bstart, bend = 0, len(text)
        for _cn, bs, be in blocks:
            if bs <= s0 <= be:
                bstart, bend = bs, be
                break
        tok_s = s0
        if kind == "stmt":
            while tok_s < s1 and masked[tok_s].isspace():
                tok_s += 1
        ls = text.rfind("\n", 0, tok_s) + 1
        nl = text.find("\n", s1)
        le = (nl + 1) if nl >= 0 else len(text)
        lead_ok = ls >= bstart and not text[ls: tok_s].strip()
        tail_txt = text[s1: (nl if nl >= 0 else len(text))]
        tail_ok = le <= bend and (not tail_txt.strip() or tail_txt.lstrip().startswith("//"))
        if lead_ok and tail_ok:
            removals.append((ls, le))
        else:
            removals.append((tok_s, s1))

    if not removals:
        return text
    out = text
    for rs, re_idx in reversed(sorted(removals)):
        out = out[:rs] + out[re_idx:]
    return out


# ------------------------------------------------------------------ RM / testcases
def infer_rm(instr: Dict[str, Any] = None) -> Tuple[str, int]:
    """(rm_type, N) from one validated instruction row. None -> comb."""
    if not instr:
        return "comb", 0
    beats, lat = instr["beats"], instr["lat"]
    if beats <= 1:
        if len(lat) == 1 and lat[0] == 0:
            return "comb", 0
        return "pipe", max(lat)
    return "multicycle", beats


def rm_func_name(rtype: str, multi_out: bool = False) -> str:
    if rtype == "multicycle":
        return "calc_multicycle"
    if rtype == "pipe" and multi_out:
        return "calc_pipe_expected"
    return "calc_expected"


def default_rm_code(rtype: str, kind: str, multi_out: bool = False) -> str:
    """Default function text, WITHOUT the 4-space class indent (added when written to file)."""
    return textwrap.dedent(_default_rm_code(rtype, kind, multi_out))


def _default_rm_code(rtype: str, kind: str, multi_out: bool = False) -> str:
    if rtype == "multicycle":
        return (
            f"    // 指令 '{kind}' 的多拍黄金计算: win[] 为凑满的输入窗口(win[0] 为包首拍), out_beat_idx 为第几个输出拍\n"
            "    virtual function void calc_multicycle(string kind, const ref dut_txn win[$],\n"
            "                                          int unsigned out_beat_idx, output dut_txn exp_txn);\n"
            "        exp_txn = init_exp_from_in(win[0]);\n"
            "        // TODO [必改]: 在此填入期望输出, 例如: exp_txn.sum_o = win[0].a_i + win[1].a_i;\n"
            "        // 注意: 对于需要校验的输出信号, 需将对应的 check 信号置 1, 例如: exp_txn.check_sum_o = 1'b1;\n"
            "    endfunction\n"
        )
    if rtype == "pipe" and multi_out:
        return (
            f"    // 指令 '{kind}' 的单拍多输出黄金计算: out_beat_idx (0..B-1) 对应指令表 out_lat 的第几个输出拍\n"
            "    virtual function void calc_pipe_expected(dut_txn in_txn, int unsigned out_beat_idx, ref dut_txn exp_txn);\n"
            "        exp_txn = init_exp_from_in(in_txn);\n"
            "        // TODO [必改]: 按 out_beat_idx 分别填入各输出拍的期望输出\n"
            "        // 注意: 对于需要校验的输出信号, 需将对应的 check 信号置 1, 例如: exp_txn.check_result_o = 1'b1;\n"
            "        case (out_beat_idx)\n"
            "            0: begin\n"
            "                // 第 1 个输出拍的期望输出与 check 置 1\n"
            "            end\n"
            "            default: begin\n"
            "                // 后续输出拍的期望输出与 check 置 1\n"
            "            end\n"
            "        endcase\n"
            "    endfunction\n"
        )
    return (
        f"    // 指令 '{kind}' 的单笔黄金计算: 由输入事务 in_txn 计算期望输出 exp_txn\n"
        "    virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);\n"
        "        exp_txn = init_exp_from_in(in_txn);\n"
        "        // TODO [必改]: 在此填入期望输出, 例如: exp_txn.result_o = in_txn.a_i + in_txn.b_i;\n"
        "        // 注意: 对于需要校验的输出信号, 需将对应的 check 信号置 1, 例如: exp_txn.check_result_o = 1'b1;\n"
        "    endfunction\n"
    )


def case_names(raw: str) -> Tuple[str, str]:
    base = (raw or "").strip().lower()
    if base.startswith("tc_"):
        base = base[3:]
    if not CASE_RE.match(base):
        raise PatchError(f"用例名 '{raw}' 非法: 需以字母开头, 只含字母/数字/下划线")
    return base, "tc_" + base


_BUILTIN_RM_CLASSES = frozenset({"dut_rm_base", "dut_rm_comb", "dut_rm_pipe", "dut_rm_multicycle"})


def infer_rm_for_case(
    instr: Optional[Dict[str, Any]], meta: Optional[Dict[str, Any]] = None
) -> Tuple[str, int, bool, str]:
    """Return (rtype, n, multi_out, func_name), respecting external RM metadata when kind is empty."""
    m = meta or {}
    if instr is not None:
        rtype, n = infer_rm(instr)
        multi_out = len(instr["lat"]) > 1
        fn = rm_func_name(rtype, multi_out)
        if m.get("origin") == "external" and m.get("rm_base") == rtype and m.get("rm_fn"):
            fn = m["rm_fn"]
            multi_out = (fn == "calc_pipe_expected")
        return rtype, n, multi_out, fn
    if m.get("origin") == "external" and m.get("rm_base") in ("comb", "pipe", "multicycle"):
        rtype = m["rm_base"]
        n = int(m.get("rm_param") or 0)
        fn = m.get("rm_fn") or rm_func_name(rtype, False)
        multi_out = (fn == "calc_pipe_expected")
        return rtype, n, multi_out, fn
    return "comb", 0, False, "calc_expected"


def _norm_custom(items: Optional[List[Dict[str, Any]]]) -> List[Dict[str, str]]:
    out: List[Dict[str, str]] = []
    for c in items or []:
        sig = (c.get("sig") or "").strip()
        val = " ".join((c.get("val") or "").split())
        if sig or val:
            out.append({"sig": sig, "val": val})
    return out


def _validate_custom_lines(tc_label: str, items: Optional[List[Dict[str, Any]]], in_sigs: List[str]) -> List[str]:
    lines: List[str] = []
    seen: Set[str] = set()
    for i, c in enumerate(items or [], 1):
        sig, val = (c.get("sig") or "").strip(), (c.get("val") or "").strip()
        if not sig or not val:
            raise PatchError(f"用例 '{tc_label}' 自定义信号第 {i} 行: 信号名和值都不能为空")
        if sig in seen:
            raise PatchError(f"用例 '{tc_label}' 自定义信号: '{sig}' 重复")
        seen.add(sig)
        if sig not in in_sigs:
            raise PatchError(f"用例 '{tc_label}' 自定义信号: '{sig}' 不是输入端口")
        lines.append(f"        txn.{sig} = {val};")
    return lines


def gen_testcase(top: str, case: Dict[str, Any], instr: Dict[str, Any], in_sigs: List[str]) -> Tuple[str, str]:
    base, tc = case_names(case["name"])
    kind = (case.get("kind") or "").strip()
    rtype, n = infer_rm(instr)
    multi_out = bool(instr and len(instr["lat"]) > 1)
    rm_cls = f"{base}_dut_rm_{rtype}"
    code = (case.get("rm_code") or "").rstrip()
    if not code.strip():
        code = default_rm_code(rtype, kind or "-", multi_out).rstrip()
    code = textwrap.indent(textwrap.dedent(code), "    ").rstrip()
    need = rm_func_name(rtype, multi_out)
    if not re.search(r"function\s+void\s+" + need + r"\b", code):
        raise PatchError(
            f"用例 '{tc}': RM 判定代码中缺少 {need} 函数 (指令 '{kind}' 推断为 dut_rm_{rtype}); "
            "请重新打开 RM判定 窗口修改"
        )
    if rtype == "comb":
        ext, sup = "dut_rm_comb", "super.new(name);"
    elif rtype == "pipe":
        ext, sup = f"dut_rm_pipe #({n})", f"super.new(name, {n});"
    else:
        ext, sup = f"dut_rm_multicycle #({n})", f"super.new(name, {n});"
    kinds = f"'{{\"{kind}\"}}" if kind else "'{}"

    custom = _validate_custom_lines(tc, case.get("custom"), in_sigs)
    cust = ""
    if custom:
        cust = (
            "\n    // 用例级自定义信号: 先保留协议默认规整, 再叠加用例级覆盖\n"
            "    virtual function void customize_txn(dut_txn txn);\n"
            "        dut_protocol::apply_ctrl_defaults(txn);\n" + "\n".join(custom) + "\n    endfunction\n"
        )
    guard = f"{top.upper()}_{tc.upper()}_SV"
    text = (
        "// =============================================================================\n"
        f"{TC_MARK}\n"
        f"// [文件功能]: 测试用例 {tc} (指令类型: {kind or '无'}, RM: {rm_cls})\n"
        "// [注意]: 本文件由 GUI 的\"生成代码\"按钮生成/覆盖, 请在 GUI 中修改配置\n"
        "// =============================================================================\n"
        f"`ifndef {guard}\n`define {guard}\n\n"
        f"class {rm_cls} extends {ext};\n"
        f"    function new(string name = \"{rm_cls}\");\n"
        f"        {sup}\n"
        "    endfunction\n\n"
        f"{code}\n"
        f"endclass : {rm_cls}\n\n"
        f"class {tc} extends base_test;\n"
        f"    `DUT_REGISTER_TEST({tc})\n\n"
        f"    function new(string name = \"{tc}\");\n"
        "        super.new(name);\n"
        "    endfunction\n\n"
        "    virtual function void build();\n"
        f"        {rm_cls} rm_inst;\n"
        "        super.build();\n"
        f"        rm_inst = new(\"{rm_cls}\");\n"
        f"        env.add_rm(rm_inst, {kinds});\n"
        "    endfunction\n\n"
        "    virtual task run_stim();\n"
        "        random_stim rnd_s = new(\"rnd_stim\");\n"
        "        start_stim(rnd_s, txn_num);\n"
        "    endtask\n"
        f"{cust}"
        f"\nendclass : {tc}\n\n"
        f"`endif // {guard}\n"
    )
    return tc, text


# ------------------------------------------------------------------ in-place SV class/method patchers
def _extract_balanced_pair(text: str, open_idx: int, open_ch: str, close_ch: str) -> Tuple[Optional[str], int]:
    if open_idx < 0 or open_idx >= len(text) or text[open_idx] != open_ch:
        return None, -1
    depth, in_str, i, n = 0, False, open_idx, len(text)
    while i < n:
        ch = text[i]
        if in_str:
            if ch == "\\" and i + 1 < n:
                i += 2
                continue
            if ch == '"':
                in_str = False
        else:
            if ch == '"':
                in_str = True
            elif ch == open_ch:
                depth += 1
            elif ch == close_ch:
                depth -= 1
                if depth == 0:
                    return text[open_idx + 1: i], i
        i += 1
    return None, -1


def _split_top_spans(s: str, sep: str = ",") -> List[Tuple[int, int]]:
    """Return [(start, end)] character offsets of top-level sep-delimited items in s."""
    spans: List[Tuple[int, int]] = []
    depth, in_str, start, i, n = 0, False, 0, 0, len(s)
    while i < n:
        ch = s[i]
        if in_str:
            if ch == "\\" and i + 1 < n:
                i += 2
                continue
            if ch == '"':
                in_str = False
            i += 1
            continue
        if ch == '"':
            in_str = True
        elif ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth = max(0, depth - 1)
        elif depth == 0 and ch == sep:
            spans.append((start, i))
            start = i + 1
        i += 1
    spans.append((start, n))
    return spans


def _find_class_span(raw_text: str, class_name: str) -> Optional[Tuple[int, int, int, int]]:
    """Return (cls_start, body_start, body_end, cls_end) for `class <class_name> ... endclass`."""
    masked = _mask_sv_comments(raw_text)
    cls_re = re.compile(
        r"^[ \t]*(?:virtual\s+)?class\s+(?:(?:automatic|static)\s+)?([A-Za-z_][A-Za-z0-9_]*)\b",
        re.M,
    )
    end_re = re.compile(r"^[ \t]*endclass\b[^\n]*", re.M)
    n, pos = len(masked), 0
    while pos < n:
        m = cls_re.search(masked, pos)
        if not m:
            break
        name = m.group(1)
        i, depth, in_str, semi = m.end(), 0, False, -1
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
        m_end = end_re.search(masked, semi + 1)
        if not m_end:
            break
        if name == class_name:
            body_start = semi + 1
            if body_start < m_end.start() and raw_text[body_start] == "\n":
                body_start += 1
            return m.start(), body_start, m_end.start(), m_end.end()
        pos = m_end.end()
    return None


def _find_method_span(body_masked: str, func_name: str) -> Optional[Tuple[int, int, str]]:
    """Return (start, end, inner_body) for `function ... <func_name>(...); ... endfunction` inside class body."""
    pat = re.compile(
        r"^[ \t]*(?:(?:virtual|static|protected|local)\s+)*function\b[^\n;]*?\b"
        + re.escape(func_name)
        + r"\s*(?:\([^;]*\))?\s*;(.*?)^[ \t]*endfunction\b[^\n]*\n?",
        re.M | re.S,
    )
    m = pat.search(body_masked)
    if not m:
        return None
    return m.start(), m.end(), m.group(1)


def _leading_comment_start(text: str, pos: int) -> int:
    """Walk backwards from `pos` across contiguous `//` comment lines."""
    prefix = text[:pos]
    lines = prefix.splitlines(keepends=True)
    take = 0
    for ln in reversed(lines):
        if re.match(r"^[ \t]*//", ln):
            take += len(ln)
        else:
            break
    return pos - take


def _patch_tc_customize_txn(
    raw_text: str, class_name: str, custom_lines: List[str], use_super: bool, rel_path: str
) -> str:
    """In-place update/insert/remove `customize_txn()` inside `class_name`, keeping everything else intact."""
    span = _find_class_span(raw_text, class_name)
    if span is None:
        raise PatchError(f"未在 {rel_path} 中找到用例类 {class_name}，无法原地回写 customize_txn()")
    _cs, bstart, bend, _ce = span
    body_raw = raw_text[bstart:bend]
    body_masked = _mask_sv_comments(body_raw)
    m_span = _find_method_span(body_masked, "customize_txn")

    if custom_lines:
        base_call = "        super.customize_txn(txn);" if use_super else "        dut_protocol::apply_ctrl_defaults(txn);"
        new_fn = (
            "    virtual function void customize_txn(dut_txn txn);\n"
            f"{base_call}\n"
            + "\n".join(custom_lines)
            + "\n    endfunction\n"
        )
        if m_span is not None:
            new_body = body_raw[:m_span[0]] + new_fn + body_raw[m_span[1]:]
        else:
            prefix = body_raw.rstrip("\n")
            sep = "\n\n" if prefix else ""
            new_body = prefix + sep + "    // 用例级自定义信号\n" + new_fn + "\n"
    else:
        if m_span is None:
            return raw_text
        # Also remove our own auto-generated comment line if immediately preceding
        rm_start = m_span[0]
        c_start = _leading_comment_start(body_raw, rm_start)
        lead_txt = body_raw[c_start:rm_start].strip()
        if lead_txt.startswith("// 用例级自定义信号"):
            rm_start = c_start
        before = body_raw[:rm_start].rstrip("\n")
        after = body_raw[m_span[1]:].lstrip("\n")
        if before and after:
            new_body = before + "\n\n" + after
        elif before:
            new_body = before + "\n"
        else:
            new_body = after
    return raw_text[:bstart] + new_body + raw_text[bend:]


def _patch_tc_build_kind(raw_text: str, class_name: str, new_kind: str, rel_path: str) -> str:
    """In-place update the `kinds` argument of the single `env.add_rm(...)` call in `class_name::build()`."""
    span = _find_class_span(raw_text, class_name)
    if span is None:
        raise PatchError(f"未在 {rel_path} 中找到用例类 {class_name}，无法原地回写 build()")
    _cs, bstart, bend, _ce = span
    body_raw = raw_text[bstart:bend]
    body_masked = _mask_sv_comments(body_raw)
    m_build = _find_method_span(body_masked, "build")
    if m_build is None:
        raise PatchError(f"类 {class_name} ({rel_path}) 未定义 build()，请直接编辑源文件")
    fn_start, fn_end, _ = m_build
    fn_raw = body_raw[fn_start:fn_end]
    fn_masked = body_masked[fn_start:fn_end]

    calls = list(re.finditer(r"\b(?:this\.)?env\.add_rm\s*\(", fn_masked))
    if len(calls) != 1:
        raise PatchError(f"类 {class_name} ({rel_path}) 的 build() 中存在 {len(calls)} 处 env.add_rm 调用，请直接编辑源文件")
    open_idx = calls[0].end() - 1
    args_str, close_idx = _extract_balanced_pair(fn_masked, open_idx, "(", ")")
    if args_str is None or close_idx < 0:
        raise PatchError(f"未能解析 {class_name}::build() 中的 env.add_rm(...) 参数，请直接编辑 {rel_path}")
    args_offset = open_idx + 1
    spans = _split_top_spans(args_str, ",")
    kinds_sv = f"'{{\"{new_kind}\"}}" if new_kind else "'{}"
    if len(spans) == 1:
        a0_end = args_offset + spans[0][1]
        while a0_end > args_offset and fn_raw[a0_end - 1].isspace():
            a0_end -= 1
        new_fn = fn_raw[:a0_end] + f", {kinds_sv}" + fn_raw[a0_end:]
    else:
        s1, e1 = spans[1]
        abs_s = args_offset + s1
        abs_e = args_offset + e1
        while abs_s < abs_e and fn_raw[abs_s].isspace():
            abs_s += 1
        while abs_e > abs_s and fn_raw[abs_e - 1].isspace():
            abs_e -= 1
        new_fn = fn_raw[:abs_s] + kinds_sv + fn_raw[abs_e:]
    new_body = body_raw[:fn_start] + new_fn + body_raw[fn_end:]
    return raw_text[:bstart] + new_body + raw_text[bend:]


def _patch_rm_class_inplace(
    raw_text: str, rm_def_class: str, new_rm_code: str, need_fn: str, is_builtin: bool, rel_path: str
) -> str:
    """In-place update RM calc_* implementation inside `rm_def_class` without altering class header/parent/new()."""
    span = _find_class_span(raw_text, rm_def_class)
    if span is None:
        raise PatchError(f"未在 {rel_path} 中找到 RM 类 {rm_def_class}，无法原地回写 RM 判定代码")
    _cs, bstart, bend, _ce = span
    body_raw = raw_text[bstart:bend]
    body_masked = _mask_sv_comments(body_raw)

    code_ind = textwrap.indent(textwrap.dedent(new_rm_code).strip("\n"), "    ") + "\n"
    if not re.search(r"\bfunction\s+void\s+" + re.escape(need_fn) + r"\b", code_ind):
        raise PatchError(f"RM 类 '{rm_def_class}': 代码中缺少 {need_fn} 函数，请重新打开 RM判定 窗口修改")

    if is_builtin:
        m_fn = _find_method_span(body_masked, need_fn)
        if m_fn is None:
            raise PatchError(f"未在内置 RM 类 {rm_def_class} ({rel_path}) 中找到函数 {need_fn}")
        rep_start, rep_end = m_fn[0], m_fn[1]
        if code_ind.lstrip().startswith("//"):
            rep_start = _leading_comment_start(body_raw, rep_start)
        new_body = body_raw[:rep_start] + code_ind + body_raw[rep_end:]
        return raw_text[:bstart] + new_body + raw_text[bend:]

    # User RM class: preserve `class ... extends ...;`, `function new(...)`, and `endclass`
    m_new = _find_method_span(body_masked, "new")
    if m_new is None:
        new_body = code_ind
    else:
        new_block = body_raw[m_new[0]:m_new[1]].rstrip("\n") + "\n"
        code_masked = _mask_sv_comments(code_ind)
        m_first_meth = re.search(
            r"^[ \t]*(?:(?:virtual|static|protected|local)\s+)*(?:function|task)\b",
            code_masked, re.M,
        )
        if m_first_meth:
            split_pos = _leading_comment_start(code_ind, m_first_meth.start())
            lead_decls = code_ind[:split_pos].strip("\n")
            methods_part = code_ind[split_pos:].lstrip("\n")
            if lead_decls.strip():
                new_body = lead_decls + "\n\n" + new_block + "\n" + methods_part
            else:
                new_body = new_block + "\n" + methods_part
        else:
            new_body = new_block + "\n" + code_ind
    return raw_text[:bstart] + new_body + raw_text[bend:]


# ------------------------------------------------------------------ entry point
def _scan_external_test_names(tests_dir: pathlib.Path, gui_tc_set: Set[str]) -> Dict[str, str]:
    """Scan tb/tests/**/*.sv for hand-written (non-TC_MARK) `DUT_REGISTER_TEST` names -> rel_path."""
    found: Dict[str, str] = {}
    if not tests_dir.is_dir():
        return found
    for fp in sorted(tests_dir.rglob("*.sv")):
        try:
            txt = fp.read_text(encoding="utf-8")
        except (OSError, UnicodeDecodeError):
            continue
        if TC_MARK in txt:
            continue
        masked = _mask_sv_comments(txt)
        for m in re.finditer(r"`DUT_REGISTER_TEST\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)", masked):
            reg = m.group(1)
            found[reg.lower()] = fp.relative_to(tests_dir.parent.parent).as_posix()
    return found


def apply_all(
    out_dir,
    cfg: Dict[str, Any],
    confirm_shared_rm: Optional[Callable[[str, str, str, List[str]], bool]] = None,
    preview=None,
) -> List[str]:
    """Patch everything. Raises PatchError (nothing is written before validation & confirmations pass)."""
    out = pathlib.Path(out_dir)
    dut, gui = cfg["dut"], cfg["gui"]
    top = dut["module"]
    in_sigs, all_sigs = signal_names(dut)
    tests_dir = out / "tb" / "tests"
    env_dir = out / "tb" / "env"

    sync_meta = cfg.setdefault("sync_meta", {})
    proto_snap = sync_meta.get("proto_snapshot")
    proto_unparsed = dict(sync_meta.get("proto_unparsed") or {})
    stim_snap = sync_meta.get("stim_snapshot")

    # ---- 1. Protocol & stimulus dirty detection + in-memory validation
    cur_instrs = gui.get("instrs", [])
    cur_in_cond = gui.get("in_cond", "")
    cur_stim = gui.get("stim", [])

    instrs_dirty = (proto_snap is None) or (cur_instrs != proto_snap.get("instrs"))
    in_cond_dirty = (proto_snap is None) or (cur_in_cond != proto_snap.get("in_cond"))
    stim_dirty = (stim_snap is None) or (cur_stim != stim_snap)

    table_txt: Optional[str] = None
    head_txt: Optional[str] = None
    hs_txt: Optional[str] = None
    by_name: Dict[str, Dict[str, Any]] = {}
    known_kinds: Set[str] = set()
    invalid_instr_err: Dict[str, str] = {}

    if instrs_dirty:
        instrs = validate_instrs(cur_instrs)
        table_txt = gen_instr_table(instrs)
        head_txt = gen_kind_head(instrs, in_sigs)
        by_name = {r["name"]: r for r in instrs}
        known_kinds = set(by_name.keys())
    else:
        for r in cur_instrs:
            nm = (r.get("name") or "").strip()
            if nm:
                known_kinds.add(nm)
            try:
                v = validate_instrs([r])[0]
                by_name[v["name"]] = v
            except PatchError as ex:
                if nm:
                    invalid_instr_err[nm] = str(ex)

    if in_cond_dirty:
        hs_txt = gen_in_handshake(cur_in_cond, all_sigs)

    cons: Optional[List[str]] = None
    if stim_dirty:
        cons = gen_stim_constraints(cur_stim, in_sigs)

    # ---- 2. Partition GUI-managed vs External hand-written testcases
    cases: List[Dict[str, Any]] = gui.get("cases", [])
    ext_cases: List[Tuple[int, Dict[str, Any]]] = []
    gui_cases: List[Tuple[int, Dict[str, Any]]] = []
    for idx, c in enumerate(cases):
        meta = c.get("meta") or {}
        if meta.get("origin") == "external":
            ext_cases.append((idx, c))
        else:
            gui_cases.append((idx, c))

    # Build shared-RM map among external cases for clear confirmation messages
    rm_sharers: Dict[Tuple[str, str], List[str]] = {}
    for _idx, c in ext_cases:
        m = c.get("meta") or {}
        rf, rdc = m.get("rm_file") or "", m.get("rm_def_class") or ""
        if rf and rdc:
            rm_sharers.setdefault((rf, rdc), []).append(m.get("reg_name") or c.get("name", ""))

    # ---- 3. Validate & plan in-place patches for modified external testcases (all in memory!)
    ext_buffers: Dict[pathlib.Path, str] = {}
    ext_buf_orig: Dict[pathlib.Path, str] = {}
    ext_patched_labels: Dict[pathlib.Path, List[str]] = {}
    rm_edit_tracker: Dict[Tuple[str, str], Tuple[str, str]] = {}  # (rm_file, rm_def_class) -> (tc_name, code)
    pending_shared_rm: List[Tuple[str, str, str, List[str]]] = []
    ext_updated_snaps: List[Tuple[Dict[str, Any], Dict[str, Any]]] = []
    modified_rm_codes: Dict[Tuple[str, str], str] = {}
    ext_untouched_cnt = 0

    def _get_buf(rel: str) -> Tuple[pathlib.Path, str]:
        fp = out / rel
        if fp not in ext_buffers:
            txt = _read(fp)
            ext_buffers[fp] = txt
            ext_buf_orig[fp] = txt
        return fp, ext_buffers[fp]

    for _idx, c in ext_cases:
        meta = c.get("meta") or {}
        snap = meta.get("snapshot") or {}
        orig_name = (snap.get("name") or meta.get("reg_name") or c.get("name") or "").strip()
        cur_name = (c.get("name") or "").strip()
        orig_kind = (snap.get("kind") or "").strip()
        cur_kind = (c.get("kind") or "").strip()
        orig_custom = _norm_custom(snap.get("custom"))
        cur_custom = _norm_custom(c.get("custom"))
        orig_rm = (snap.get("rm_code") or "").strip()
        cur_rm = (c.get("rm_code") or "").strip()

        name_changed = (cur_name != orig_name)
        kind_changed = (cur_kind != orig_kind)
        custom_changed = (cur_custom != orig_custom)
        rm_changed = (cur_rm != orig_rm)

        if not (name_changed or kind_changed or custom_changed or rm_changed):
            ext_untouched_cnt += 1
            continue

        src_rel = meta.get("source_file") or ""
        cls_name = meta.get("class_name") or orig_name
        if not src_rel:
            raise PatchError(f"手写用例 '{orig_name}' 缺少源文件路径信息，请重新打开 GUI 同步后再试")

        if name_changed:
            raise PatchError(
                f"手写用例 '{orig_name}' 来自 {src_rel}，不支持在 GUI 中直接改名（可能影响继承与引用）；"
                "请恢复原名或直接编辑源文件"
            )

        if kind_changed:
            if cur_kind and cur_kind not in known_kinds:
                raise PatchError(f"用例 '{orig_name}': 指令类型 '{cur_kind}' 不在指令类型表中")
            if meta.get("rm_inherited_from_tc"):
                raise PatchError(
                    f"手写用例 '{orig_name}' 的 RM 绑定继承自父类 build()，为避免修改父类或导致重复挂载 RM，"
                    f"请直接编辑 {src_rel}"
                )
            if meta.get("multi_rm"):
                raise PatchError(
                    f"手写用例 '{orig_name}' 的 build() 挂载了多个 RM，暂不支持在 GUI 直接修改指令类型，"
                    f"请直接编辑 {src_rel}"
                )
            if meta.get("multi_kind"):
                raise PatchError(
                    f"手写用例 '{orig_name}' 认领了多个指令类型，暂不支持在 GUI 直接覆盖，"
                    f"请直接编辑 {src_rel}"
                )
            # Check RM base compatibility when switching to a known instruction
            if cur_kind and cur_kind in by_name and meta.get("rm_base"):
                new_rtype, _n = infer_rm(by_name[cur_kind])
                if new_rtype != meta["rm_base"]:
                    raise PatchError(
                        f"手写用例 '{orig_name}' 的 RM 继承自 dut_rm_{meta['rm_base']}，"
                        f"而指令 '{cur_kind}' 需要 dut_rm_{new_rtype}；为避免破坏原有 RM 继承，请直接编辑 {src_rel}"
                    )
            fp, buf = _get_buf(src_rel)
            ext_buffers[fp] = _patch_tc_build_kind(buf, cls_name, cur_kind, src_rel)
            ext_patched_labels.setdefault(fp, []).append(f"{cls_name}::build")

        if custom_changed:
            if meta.get("complex_custom"):
                raise PatchError(
                    f"手写用例 '{orig_name}' 的 customize_txn() 包含条件分支或其他复杂手写逻辑，"
                    f"为防止丢失代码拒绝自动覆盖；请直接编辑 {src_rel}"
                )
            inherited_sigs = set(meta.get("inherited_custom_sigs") or [])
            cur_sig_set = {x["sig"] for x in cur_custom}
            removed_inherited = sorted(inherited_sigs - cur_sig_set)
            if meta.get("parent_has_custom") and removed_inherited:
                raise PatchError(
                    f"手写用例 '{orig_name}' 的自定义信号 {', '.join(removed_inherited)} 来自父类 customize_txn()，"
                    "无法仅在子类删除；请直接编辑父类文件"
                )
            custom_lines = _validate_custom_lines(orig_name, cur_custom, in_sigs)
            fp, buf = _get_buf(src_rel)
            ext_buffers[fp] = _patch_tc_customize_txn(
                buf, cls_name, custom_lines, bool(meta.get("parent_has_custom")), src_rel
            )
            ext_patched_labels.setdefault(fp, []).append(f"{cls_name}::customize_txn")

        if rm_changed:
            rm_rel = meta.get("rm_file") or ""
            rm_def_cls = meta.get("rm_def_class") or ""
            if not rm_rel or not rm_def_cls:
                raise PatchError(
                    f"手写用例 '{orig_name}' 未定位到可原地回写的 RM 类定义，请直接编辑 {src_rel}"
                )
            instr = by_name.get(cur_kind) if cur_kind else None
            rtype, _n, multi_out, need_fn = infer_rm_for_case(instr, meta)
            code_to_write = (c.get("rm_code") or "").rstrip()
            if not code_to_write.strip():
                code_to_write = default_rm_code(rtype, cur_kind or "-", multi_out).rstrip()

            rm_key = (rm_rel, rm_def_cls)
            if rm_key in rm_edit_tracker:
                prev_tc, prev_code = rm_edit_tracker[rm_key]
                if prev_code.strip() != code_to_write.strip():
                    raise PatchError(
                        f"用例 '{prev_tc}' 与 '{orig_name}' 共用 RM 类 {rm_def_cls} ({rm_rel})，"
                        "但在 GUI 中修改为不同内容，产生冲突；请统一修改或直接编辑源文件"
                    )
            else:
                rm_edit_tracker[rm_key] = (orig_name, code_to_write)
                is_builtin = rm_def_cls in _BUILTIN_RM_CLASSES
                sharers = rm_sharers.get(rm_key, [orig_name])
                if meta.get("rm_shared") or is_builtin or len(sharers) > 1:
                    pending_shared_rm.append((orig_name, rm_def_cls, rm_rel, sharers))
                fp_rm, buf_rm = _get_buf(rm_rel)
                ext_buffers[fp_rm] = _patch_rm_class_inplace(
                    buf_rm, rm_def_cls, code_to_write, need_fn, is_builtin, rm_rel
                )
                ext_patched_labels.setdefault(fp_rm, []).append(f"{rm_def_cls}::{need_fn}")
                modified_rm_codes[rm_key] = (c.get("rm_code") or "")

        new_snap = {
            "name": cur_name,
            "kind": cur_kind,
            "custom": copy.deepcopy(cur_custom),
            "rm_code": c.get("rm_code") or "",
        }
        ext_updated_snaps.append((meta, new_snap))

    # ---- 4. Validate & generate GUI-managed testcases in memory
    tcs: Dict[str, str] = {}
    for _idx, c in gui_cases:
        kind = (c.get("kind") or "").strip()
        if kind:
            if kind not in known_kinds:
                raise PatchError(f"用例 '{c.get('name')}': 指令类型 '{kind}' 不在指令类型表中")
            if kind in invalid_instr_err:
                raise PatchError(f"用例 '{c.get('name')}' 引用的指令类型无法推断 RM: {invalid_instr_err[kind]}")
        tc, txt = gen_testcase(top, c, by_name.get(kind), in_sigs)
        if tc in tcs:
            raise PatchError(f"用例名重复: {tc}")
        tcs[tc] = txt

    # Safety checks for GUI-managed testcases: never overwrite hand-written files or collide with external TCs
    ext_reg_lower: Dict[str, str] = {}
    for _idx, c in ext_cases:
        m = c.get("meta") or {}
        for nm in (m.get("reg_name"), m.get("class_name"), c.get("name")):
            if nm:
                ext_reg_lower[nm.strip().lower()] = m.get("source_file") or "手写文件"
    disk_ext_lower = _scan_external_test_names(tests_dir, set(tcs.keys()))
    for k, v in disk_ext_lower.items():
        ext_reg_lower.setdefault(k, v)

    for tc in tcs:
        if tc == "tc_sanity":
            raise PatchError("用例名 'tc_sanity' 为内置基础用例, 请换一个用例名")
        if tc.lower() in ext_reg_lower:
            raise PatchError(
                f"用例名 '{tc}' 与手写用例 ({ext_reg_lower[tc.lower()]}) 重名，为防止类重定义拒绝生成；请换一个用例名"
            )
        fp = tests_dir / f"{tc}.sv"
        if fp.is_file():
            existing = fp.read_text(encoding="utf-8")
            if TC_MARK not in existing:
                raise PatchError(
                    f"tb/tests/{tc}.sv 已存在且为手写文件（无 GUI 托管标记），拒绝整文件覆盖；请换一个用例名"
                )

    # ---- 5. Confirm shared/builtin RM edits BEFORE writing any file to disk
    for tc_name, rm_cls, rm_rel, sharers in pending_shared_rm:
        if confirm_shared_rm is None:
            raise PatchError(
                f"用例 '{tc_name}' 修改了共享/内置 RM 类 {rm_cls} ({rm_rel})，为防止影响其他用例已中止写入；"
                "请确认后再修改或直接编辑源文件"
            )
        if not confirm_shared_rm(tc_name, rm_cls, rm_rel, sharers):
            raise PatchError(f"已取消修改共享 RM 类 {rm_cls} ({rm_rel})，本次未写入任何文件")

    # ---- 6. Prepare protocol / txn / pkg edits in memory before writing
    proto_fp = env_dir / "dut_protocol.sv"
    proto_new_txt: Optional[str] = None
    selected = gui.get("flow", {})
    flow_dirty = selected != sync_meta.get("flow", {})
    if instrs_dirty or in_cond_dirty or flow_dirty:
        pt = _read(proto_fp)
        if instrs_dirty and table_txt is not None and head_txt is not None:
            pt = _replace_function(pt, "get_instruction_table", table_txt)
            pt = _replace_function(pt, "is_kind_head", head_txt)
        if in_cond_dirty and hs_txt is not None:
            pt = _replace_function(pt, "is_in_handshake", hs_txt)
        if flow_dirty:
            block = flow.BLOCK.search(pt)
            if not block:
                raise PatchError("旧工程缺少 FLOW 区块，请先备份并升级工程")
            pins = {p["name"]:p["direction"] for p in dut["ports"] if p.get("scalar") and p["name"] in all_sigs}
            try:
                new_block = flow.render(selected,pins)
                if flow.render(json.loads(block[1]),pins) != block[0]:
                    raise PatchError("FLOW 区块有手写修改，请先合并")
            except ValueError as e:
                raise PatchError(str(e)) from e
            pt = pt[:block.start()] + new_block + pt[block.end():]
        proto_new_txt = pt

    txn_fp = env_dir / "dut_txn.sv"
    txn_new_txt: Optional[str] = None
    if stim_dirty and cons is not None:
        tt = _read(txn_fp)
        tt = strip_simple_stim_outside_managed(tt, in_sigs)
        tt = re.sub(
            r"^([ \t]*)(constraint\s+c_user_custom\s*\{)[ \t]*([^\n{}]*)\}",
            lambda m: (
                f"{m.group(1)}{m.group(2)}\n"
                + (f"{m.group(1)}    {m.group(3).strip()}\n" if m.group(3).strip() else "")
                + f"{m.group(1)}}}"
            ),
            tt, count=1, flags=re.M,
        )
        tt = _patch_marked(tt, r"^[ \t]*constraint\s+c_user_custom\s*\{[^\n]*\n", cons, "        ", True)
        txn_new_txt = tt

    # Prepare a single recoverable batch, including removals and the package.
    changes = {}
    def _write(path, text):
        if path.is_file() and _read(path) == text:
            return False
        changes[path.relative_to(out).as_posix()] = text
        return True
    if flow_dirty and (out/STATE).exists():
        state = json.loads(_read(out/STATE))
        state["flow"] = selected
        _write(out/STATE,json.dumps(state,ensure_ascii=False,indent=2))
    msgs: List[str] = []

    if proto_new_txt is not None:
        msgs.append(
            f"回写 tb/env/dut_protocol.sv ({len(cur_instrs)} 条指令类型)"
            if _write(proto_fp, proto_new_txt)
            else "dut_protocol.sv 无变化"
        )
    else:
        msgs.append("dut_protocol.sv 无变化")

    if txn_new_txt is not None and cons is not None:
        msgs.append(
            f"回写 tb/env/dut_txn.sv ({len(cons)} 条激励约束)"
            if _write(txn_fp, txn_new_txt)
            else "dut_txn.sv 无变化"
        )
    else:
        msgs.append("dut_txn.sv 无变化")

    # Write in-place patched external files
    for fp, buf in ext_buffers.items():
        rel = fp.relative_to(out).as_posix()
        labels = ", ".join(ext_patched_labels.get(fp, []))
        if buf != ext_buf_orig[fp] and _write(fp, buf):
            msgs.append(f"原地回写手写文件 {rel} ({labels})")
        else:
            msgs.append(f"{rel} 无变化")
    if ext_untouched_cnt:
        msgs.append(f"手写用例无改动，已跳过 {ext_untouched_cnt} 个")

    # Write GUI-managed testcases
    for tc, txt in tcs.items():
        fp = tests_dir / f"{tc}.sv"
        changed = _write(fp, txt)
        msgs.append(f"生成用例 tb/tests/{tc}.sv" if changed else f"tb/tests/{tc}.sv 无变化")

    # Clean up deleted GUI-managed testcases (ONLY those with TC_MARK)
    removed_tcs: List[str] = []
    for old in cfg.get("generated_tcs", []):
        if old not in tcs:
            fp = tests_dir / f"{old}.sv"
            if fp.is_file() and TC_MARK in fp.read_text(encoding="utf-8"):
                changes[fp.relative_to(out).as_posix()] = None
                removed_tcs.append(old)
                msgs.append(f"删除已移除的用例文件 tb/tests/{old}.sv")


    # Update dut_pkg.sv includes (ONLY GUI-managed tcs; dedup by exact path AND basename)
    comment_re = re.compile(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/', re.S)
    pkg_fp = env_dir / "dut_pkg.sv"
    t = _read(pkg_fp)
    for old in removed_tcs:
        t = re.sub(r'^[ \t]*`include\s+"' + re.escape(f"{old}.sv") + r'"[^\n]*\n?', "", t, flags=re.M)
    block_re = re.compile(
        r"^[ \t]*" + re.escape(BEGIN_KEY) + r"[^\n]*\n.*?^[ \t]*" + re.escape(END) + r"[^\n]*\n?",
        re.M | re.S,
    )
    outside = comment_re.sub(
        lambda m: m.group(0) if m.group(0).startswith('"') else "",
        block_re.sub("", t),
    )
    outside_raw_incs = re.findall(r'^[ \t]*`include\s+"([^"]+)"', outside, re.M)
    outside_incs = set(outside_raw_incs) | {pathlib.PurePosixPath(x).name for x in outside_raw_incs}
    inc = [f'`include "{tc}.sv"' for tc in tcs if f"{tc}.sv" not in outside_incs]
    t = _patch_marked(t, r"^[ \t]*endpackage", inc, "    ", False)
    msgs.append(f"回写 tb/env/dut_pkg.sv (include {len(inc)} 个用例)" if _write(pkg_fp, t) else "dut_pkg.sv 无变化")

    if preview is not None:
        preview(changes)
        return msgs
    commit(out,changes)
    cfg["generated_tcs"] = list(tcs)
    sync_meta["flow"] = dict(selected)
    # ---- 8. Refresh snapshots in cfg so subsequent generates without edits are clean no-ops
    for meta, new_snap in ext_updated_snaps:
        meta["snapshot"] = new_snap
    # Propagate shared RM changes to sibling external cases sharing the same modified (rm_file, rm_def_class)
    if modified_rm_codes:
        for _idx, c in ext_cases:
            m = c.get("meta") or {}
            rm_key = (m.get("rm_file") or "", m.get("rm_def_class") or "")
            if rm_key in modified_rm_codes:
                new_code = modified_rm_codes[rm_key]
                c["rm_code"] = new_code
                if isinstance(m.get("snapshot"), dict):
                    m["snapshot"]["rm_code"] = new_code

    sync_meta["proto_snapshot"] = {
        "in_cond": cur_in_cond,
        "instrs": copy.deepcopy(cur_instrs),
    }
    if instrs_dirty:
        proto_unparsed["instrs"] = False
    if in_cond_dirty:
        proto_unparsed["in_cond"] = False
    sync_meta["proto_unparsed"] = proto_unparsed
    sync_meta["stim_snapshot"] = copy.deepcopy(cur_stim)
    return msgs
