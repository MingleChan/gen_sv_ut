"""Lightweight SystemVerilog symbol lookup for incomplete RM editor buffers."""

import re
from bisect import bisect_left
from dataclasses import dataclass

from .syntax import _SV_KEYWORDS, _SV_TYPES


_ID = r"[a-zA-Z_]\w*"
_TRIVIA = re.compile(
    r'//[^\n]*(?P<line_end>\Z)?|/\*.*?(?:\*/|(?P<block_end>\Z))'
    r'|"(?:\\.|[^"\\\n])*(?:"|(?P<string_end>\\?\Z)|(?=\n))', re.S)
_DIRECTIVE = re.compile(
    r"`(define|undef|undefineall|ifdef|ifndef|elsif|else|endif|include)\b"
    rf"(?:[ \t]+({_ID}))?(?:[^\n\\]|\\.)*",
    re.S)
_TOKEN = re.compile(r"[`$]?[a-zA-Z_]\w*|::|\S")
_KEYWORDS = set(_SV_KEYWORDS.split("|"))
_TYPES = set(_SV_TYPES.split("|"))
_QUALIFIERS = set("static automatic local protected rand randc const input output inout ref var".split())


def _mask(text):
    # Tab may precede the highlighter, including after a multi-line paste.
    blocked = False

    def replace(match):
        nonlocal blocked
        blocked = match.lastgroup is not None
        return "\n" * match[0].count("\n") or " "

    return _TRIVIA.sub(replace, text), blocked


def _preprocess(code, macros):
    def directive(match):
        op, name = match.groups()
        if op == "define" and name:
            macros.add(name)
        elif op == "undef":
            macros.discard(name)
        elif op == "undefineall":
            macros.clear()
        return "\n"

    return _DIRECTIVE.sub(directive, code)


def project_macros(root, rm_file="", rm_class=""):
    """Read once per popup. Avoid scanning unrelated tests or stale saved RM bodies."""
    macros = set()
    if root is None:
        return macros
    for rel in ("rtl/rtl.f", "tb/tb.f"):
        try:
            text = (root / rel).read_text(encoding="utf8", errors="replace")
        except OSError:
            continue
        for values in re.findall(r"(?:^|\s)\+define\+(\S+)", _mask(text)[0]):
            for value in values.split("+"):
                name = value.partition("=")[0]
                if re.fullmatch(_ID, name):
                    macros.add(name)
    if rm_file and rm_class:
        from .patcher import _find_class_span
        try:
            source = (root / rm_file).read_text(encoding="utf8", errors="replace")
        except OSError:
            return macros
        span = _find_class_span(source, rm_class)
        if span:
            _preprocess(_mask(source[:span[0]])[0], macros)
    return macros


@dataclass(frozen=True)
class Symbol:
    kind: str
    type_name: str = ""
    array: str = ""


_PAIRS = {"(": ")", "[": "]", "{": "}"}


def _groups(tokens):
    """Keep nested calls, dimensions and initializers intact when splitting lists."""
    stack = []
    for i, token in enumerate(tokens):
        if token in _PAIRS:
            if not stack:
                start = i
            stack.append(_PAIRS[token])
        elif not stack:
            yield token
        elif token == stack[-1]:
            stack.pop()
            if not stack:
                yield " ".join(tokens[start:i+1])
    if stack:
        yield " ".join(tokens[start:])


def _parts(tokens, separator=","):
    start = 0
    for i, token in enumerate(tokens):
        if token == separator:
            yield tokens[start:i]
            start = i + 1
    yield tokens[start:]


def _inside(group):
    end = -1 if group.endswith(_PAIRS[group[0]]) else None
    return list(_groups(_TOKEN.findall(group[1:end])))


def _type_name(part):
    """Recognize a type, rejecting expressions such as 'return x' and 'obj.x'."""
    if part[0] in ("struct", "union", "enum"):
        return part[0]
    part = [p for p in part if not p.startswith("[") and p not in ("signed", "unsigned")]
    if not part:
        return "logic"  # implicit packed type
    if len(part) >= 3 and part[-2] == "#" and part[-1].startswith("("):
        part = part[:-2]
    while len(part) >= 3 and part[1] == "::":
        part = part[2:]
    if len(part) == 1 and re.fullmatch(_ID, part[0]) and part[0] not in _KEYWORDS:
        return part[0]


def _declare(tokens, symbols, kind="局部变量"):
    """Parse a declaration list or ANSI arguments, inheriting omitted types."""
    inherited = ""
    for part in _parts(tokens):
        if "=" in part:
            part = part[:part.index("=")]
        if not part:
            continue
        array = ""
        while part and part[-1].startswith("["):
            array = part.pop().replace(" ", "")
        if not part or not re.fullmatch(_ID, part[-1]):
            continue
        name = part.pop()
        writable = "output" in part or "inout" in part or ("ref" in part and "const" not in part)
        while part and part[0] in _QUALIFIERS:
            part.pop(0)
        if part and part[0] in ("parameter", "localparam", "typedef"):
            kind = "类型" if part.pop(0) == "typedef" else "常量"
        if part:
            inherited = _type_name(part)
            if not inherited:
                return
            if inherited == "enum" and part[-1].startswith("{"):
                for item in _parts(_inside(part[-1])):
                    if item and re.fullmatch(_ID, item[0]):
                        symbols[item[0]] = Symbol("枚举值")
            if inherited == "dut_txn" and kind == "形参":
                inherited = "exp_txn" if writable else "in_txn"
        elif not inherited and kind in ("局部变量", "循环变量"):
            return
        if name not in _KEYWORDS and name not in _TYPES:
            symbols[name] = Symbol(kind, inherited, array)


def _scopes(code):
    """Collect declarations only in scopes still open at the cursor."""
    stack = [("root", {})]
    tokens = list(_groups(_TOKEN.findall(code)))
    start = i = 0
    while i < len(tokens):
        token = tokens[i]
        i += 1
        if token in ("function", "task"):
            stack.append((token, {}))
        elif token in ("endfunction", "endtask", "end"):
            if len(stack) > 1:
                stack.pop()
        elif token == "begin":
            stack.append(("begin", {}))
        elif token in ("for", "foreach") and i < len(tokens) and tokens[i].startswith("("):
            header = _inside(tokens[i])
            i += 1
            loop = {}
            if token == "for":
                _declare(next(_parts(header, ";")), loop, "循环变量")
            elif header and header[-1].startswith("["):
                for name in _inside(header[-1]):
                    if re.fullmatch(_ID, name):
                        loop[name] = Symbol("循环变量")
            stack.append(("loop", loop))
        elif token == ";":
            statement = tokens[start:i-1]
            if start and tokens[start-1] in ("function", "task") and statement:
                args = statement.pop() if statement[-1].startswith("(") else ""
                if statement:
                    stack[-2][1][statement[-1]] = Symbol("函数" if tokens[start-1] == "function" else "任务")
                if args:
                    _declare(_inside(args), stack[-1][1], "形参")
            else:
                _declare(statement, stack[-1][1])
        else:
            continue
        if token in (";", "end"):
            while stack[-1][0] == "loop":
                stack.pop()
        if token in ("begin", "end", "endfunction", "endtask") and tokens[i:i+1] == [":"]:
            i += 2  # optional block label
        start = i
    visible = {}
    for _, scope in stack:
        visible.update(scope)
    return visible, stack[0][1]


def _names(kind, words):
    return sorted((name, kind) for name in words.split())


_LANGUAGE = sorted([(name, "关键字") for name in _KEYWORDS] +
                   [(name, "类型") for name in _TYPES | {"dut_protocol", "dut_logger", "dut_vif_t", "dut_pkg"}])
_DEFINE = [("define", "预处理")]
_DIRECTIVES = _names("预处理", "undef undefineall ifdef ifndef elsif else endif include "
                     "timescale default_nettype resetall pragma line __FILE__ __LINE__")
_SYSTEM = _names("系统调用", "bits clog2 signed unsigned cast size high low left right increment "
                 "dimensions unpacked_dimensions countbits countones isunknown onehot onehot0 "
                 "sformatf sformat display write strobe monitor time realtime timeformat random "
                 "urandom urandom_range test$plusargs value$plusargs error warning info fatal "
                 "finish stop itor rtoi realtobits bitstoreal ceil floor sqrt pow log10 ln")
_TXN = sorted(_names("事务字段", "txn_id timestamp channel idle_cycles beat_valid global_id_alloc") +
              _names("事务方法", "clone copy copy_metadata copy_inputs copy_outputs compare compare_fields "
                     "sprint sprint_inputs sprint_outputs randomize pre_randomize post_randomize"))
_RM = (_names("RM 成员", "name vif log in_mbx exp_mbx produced_cnt owned_kinds tick due") +
       _names("RM 方法", "init_exp_from_in accepts busy on_reset schedule_exp bind_channels calc_expected"))
_PROTOCOL = _names("静态方法", "get_instruction_table is_kind_head apply_ctrl_defaults is_in_handshake "
                   "is_out_handshake get_instruction_kinds get_instr_cfg get_beat_kind")
_LOG = _names("日志方法", "info debug warn error fatal report_summary")
_QUEUE = _names("队列方法", "size push_back push_front pop_back pop_front insert delete")
_MEMBER = re.compile(rf"\b({_ID})\s*(\[(?:[^\[\];]|\[[^\[\];]*\])+\])?\s*\.\s*\Z")
_WORD = re.compile(r"(?<![\w$])([`$]?)((?:[a-zA-Z_][\w$]*)?)\Z")


def _matches(prefix, *groups):
    """Prefer earlier groups on collisions. Port groups may contain thousands of names."""
    found = {}
    for group in groups:
        start = bisect_left(group, (prefix,))
        stop = bisect_left(group, (prefix + "\U0010ffff",))
        for name, kind in group[start:stop]:
            if name != prefix:
                found.setdefault(name, kind)
    if found:
        return prefix, list(found.items())


class RMNames:
    def __init__(self, inputs, outputs, multicycle=False, macros=(), params=(), rtype=""):
        self.inputs = sorted({(n, "输入") for n in inputs})
        self.outputs = sorted({(n, "输出") for n in outputs} |
                              {("check_"+n, "检查标志") for n in outputs})
        transactions = [("exp_txn", "事务"), ("win[0]" if multicycle else "in_txn", "事务")]
        self.all_names = sorted(self.inputs + self.outputs + transactions)
        self.params = sorted((name, "DUT 参数") for name in params)
        self.macros = set(macros) | {"DUT_LOG_DBG"}
        self.rm = list(_RM)
        if multicycle:
            self.rm += _names("RM 成员", "WINDOW_LEN win_q target_beats kinds is_window_complete calc_multicycle")
        elif rtype == "pipe":
            self.rm += _names("RM 成员", "LATENCY eff_latency clear_pipeline calc_pipe_expected")
        self.rm.sort()
        self.previous = None

    def _members(self, code, prefix):
        match = _MEMBER.search(code, code.rfind(";") + 1)
        if not match or code[:match.start()].rstrip().endswith((".", "::")):
            return
        name, index = match.groups()
        if name in ("this", "super"):
            fields = sorted((n, s.kind) for n, s in self.fields.items()) if name == "this" else []
            return _matches(prefix, fields, self.rm)
        symbol = self.visible.get(name)
        if symbol:
            if symbol.array and not index:
                if symbol.array.startswith("[$"):
                    return _matches(prefix, _QUEUE)
                return
            name = symbol.type_name
        if name == "win" and not index:
            return _matches(prefix, _QUEUE)
        if name in ("in_txn", "win"):
            return _matches(prefix, self.inputs, _TXN)
        if name == "exp_txn":
            return _matches(prefix, self.outputs, _TXN)
        if name == "dut_txn":
            return _matches(prefix, self.inputs, self.outputs, _TXN)
        if name in ("log", "dut_logger"):
            return _matches(prefix, _LOG)

    def lookup(self, text):
        """Return the replaceable prefix (without ` or $) and ordered menu items."""
        word = _WORD.search(text, text.rfind("\n") + 1)
        if not word:
            return
        sigil, prefix = word.groups()
        before = text[:word.start()]
        if not prefix and not sigil and not before.rstrip(" \t").endswith((".", "::")):
            return
        # Reuse the same scopes while typing a word, or on Tab after the popup.
        if before != self.previous:
            self.code, self.blocked = _mask(before)
            self.defined = self.macros.copy()
            self.visible, self.fields = _scopes(_preprocess(self.code, self.defined))
            self.local = sorted((name, s.kind) for name, s in self.visible.items())
            self.previous = before
        if self.blocked:
            return
        code = self.code
        if sigil == "$":
            if not prefix and code.rstrip().endswith("["):
                return  # queue dimension [$]
            return _matches(prefix, _SYSTEM)
        if sigil == "`" or re.search(r"`(?:ifdef|ifndef|elsif|undef)[ \t]+\Z", code):
            macros = sorted((name, "宏") for name in self.defined)
            if sigil:
                return _matches(prefix, macros, _DEFINE, _DIRECTIVES)
            return _matches(prefix, macros)
        if re.search(r"`define[ \t]+\Z", code):
            return
        if code.rstrip().endswith("."):
            return self._members(code, prefix)
        if code.rstrip().endswith("::"):
            if re.search(r"\bdut_protocol\s*::\s*\Z", code):
                return _matches(prefix, _PROTOCOL)
            if re.search(r"\bdut_pkg\s*::\s*\Z", code):
                return _matches(prefix, self.params)
            return
        if code.rstrip().endswith(("$", "`", "'")):
            return
        return _matches(prefix, self.local, self.all_names, self.params, self.rm, _LANGUAGE)
