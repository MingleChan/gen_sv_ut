# -*- coding: utf-8 -*-
"""Patch GUI configuration into the generated UT sources (pure stdlib, no tkinter)."""

import pathlib
import re
import textwrap
from typing import Any, Dict, List, Tuple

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


def _write(p: pathlib.Path, text: str) -> bool:
    if p.is_file() and p.read_text(encoding="utf-8").replace("\r\n", "\n") == text:
        return False
    p.parent.mkdir(parents=True, exist_ok=True)
    with open(p, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return True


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
        return head + "        return 1'b0;\n    endfunction\n"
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

    custom = []
    seen = set()
    for i, c in enumerate(case.get("custom") or [], 1):
        sig, val = (c.get("sig") or "").strip(), (c.get("val") or "").strip()
        if not sig or not val:
            raise PatchError(f"用例 '{tc}' 自定义信号第 {i} 行: 信号名和值都不能为空")
        if sig in seen:
            raise PatchError(f"用例 '{tc}' 自定义信号: '{sig}' 重复")
        seen.add(sig)
        if sig not in in_sigs:
            raise PatchError(f"用例 '{tc}' 自定义信号: '{sig}' 不是输入端口")
        custom.append(f"        txn.{sig} = {val};")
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


# ------------------------------------------------------------------ entry point
def apply_all(out_dir, cfg: Dict[str, Any]) -> List[str]:
    """Patch everything. Raises PatchError (nothing is written before validation passes)."""
    out = pathlib.Path(out_dir)
    dut, gui = cfg["dut"], cfg["gui"]
    top = dut["module"]
    in_sigs, all_sigs = signal_names(dut)

    # ---- validate / generate everything in memory first
    instrs = validate_instrs(gui.get("instrs", []))
    table_txt = gen_instr_table(instrs)
    head_txt = gen_kind_head(instrs, in_sigs)
    hs_txt = gen_in_handshake(gui.get("in_cond", ""), all_sigs)
    cons = gen_stim_constraints(gui.get("stim", []), in_sigs)

    by_name = {r["name"]: r for r in instrs}
    tcs: Dict[str, str] = {}
    for c in gui.get("cases", []):
        kind = (c.get("kind") or "").strip()
        if kind and kind not in by_name:
            raise PatchError(f"用例 '{c.get('name')}': 指令类型 '{kind}' 不在指令类型表中")
        tc, txt = gen_testcase(top, c, by_name.get(kind), in_sigs)
        if tc in tcs:
            raise PatchError(f"用例名重复: {tc}")
        tcs[tc] = txt

    tests_dir = out / "tb" / "tests"
    env_dir = out / "tb" / "env"
    # Pre-check testcase file safety before writing anything to disk
    comment_re = re.compile(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/', re.S)
    for tc in tcs:
        if tc == "tc_sanity":
            raise PatchError("用例名 'tc_sanity' 为内置基础用例, 请换一个用例名")
        fp = tests_dir / f"{tc}.sv"
        if fp.is_file():
            existing = fp.read_text(encoding="utf-8")
            if TC_MARK not in existing:
                clean = comment_re.sub(lambda m: m.group(0) if m.group(0).startswith('"') else "", existing)
                if not re.search(r"`DUT_REGISTER_TEST\s*\(", clean):
                    raise PatchError(
                        f"tb/tests/{tc}.sv 已存在且不是已注册用例 (`DUT_REGISTER_TEST`), 拒绝覆盖; 请换一个用例名"
                    )

    msgs: List[str] = []

    p = env_dir / "dut_protocol.sv"
    t = _read(p)
    t = _replace_function(t, "get_instruction_table", table_txt)
    t = _replace_function(t, "is_kind_head", head_txt)
    t = _replace_function(t, "is_in_handshake", hs_txt)
    msgs.append(f"回写 tb/env/dut_protocol.sv ({len(instrs)} 条指令类型)" if _write(p, t) else "dut_protocol.sv 无变化")

    p = env_dir / "dut_txn.sv"
    t = _read(p)
    lines = cons if cons else []
    t = _patch_marked(t, r"^[ \t]*constraint\s+c_user_custom\s*\{[^\n]*\n", lines, "        ", True)
    msgs.append(f"回写 tb/env/dut_txn.sv ({len(cons)} 条激励约束)" if _write(p, t) else "dut_txn.sv 无变化")

    tests_dir.mkdir(parents=True, exist_ok=True)
    for tc, txt in tcs.items():
        fp = tests_dir / f"{tc}.sv"
        changed = _write(fp, txt)
        msgs.append(f"生成用例 tb/tests/{tc}.sv" if changed else f"tb/tests/{tc}.sv 无变化")
    removed_tcs: List[str] = []
    for old in cfg.get("generated_tcs", []):
        if old not in tcs:
            fp = tests_dir / f"{old}.sv"
            if fp.is_file() and TC_MARK in fp.read_text(encoding="utf-8"):
                fp.unlink()
                removed_tcs.append(old)
                msgs.append(f"删除已移除的用例文件 tb/tests/{old}.sv")
    cfg["generated_tcs"] = list(tcs.keys())

    p = env_dir / "dut_pkg.sv"
    t = _read(p)
    # Remove any dead outside `include` lines for unlinked testcase files
    for old in removed_tcs:
        t = re.sub(r'^[ \t]*`include\s+"' + re.escape(f"{old}.sv") + r'"[^\n]*\n?', "", t, flags=re.M)
    # Skip adding duplicate `include` inside GUI-MANAGED if already included outside the managed block
    block_re = re.compile(
        r"^[ \t]*" + re.escape(BEGIN_KEY) + r"[^\n]*\n.*?^[ \t]*" + re.escape(END) + r"[^\n]*\n?",
        re.M | re.S,
    )
    outside = comment_re.sub(
        lambda m: m.group(0) if m.group(0).startswith('"') else "",
        block_re.sub("", t),
    )
    outside_incs = set(re.findall(r'^[ \t]*`include\s+"([^"]+)"', outside, re.M))
    inc = [f'`include "{tc}.sv"' for tc in tcs if f"{tc}.sv" not in outside_incs]
    t = _patch_marked(t, r"^[ \t]*endpackage", inc, "    ", False)
    msgs.append(f"回写 tb/env/dut_pkg.sv (include {len(inc)} 个用例)" if _write(p, t) else "dut_pkg.sv 无变化")
    return msgs
