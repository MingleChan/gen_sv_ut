import pathlib
import re
import sys
from functools import lru_cache
from typing import Dict, List, Optional, Tuple

from .model import DutInfo, ParamInfo, PortInfo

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

        functions = {}

        def _expand(line: str, active: Tuple[str, ...] = ()) -> str:
            if "`" not in line:
                return line
            parts, pos = [], 0
            for token in cls.MACRO_RE.finditer(line):
                name = token[1]
                if token.start() < pos or not name or name not in macros or name in active:
                    continue
                end, body = token.end(), macros[name]
                if body is None:
                    if end == len(line) or line[end] != "(":
                        continue
                    args, end = SvRtlParser.extract_balanced(line,end)
                    keys, body = functions[name]
                    values = SvRtlParser.split_top_level(args)
                    if len(keys) != len(values):
                        raise ValueError(f"Invalid argument count for macro {name}")
                    pairs = dict(zip(keys,values))
                    body = re.sub(r'\b\w+\b',lambda m:pairs.get(m[0],m[0]),body).replace("``","")
                parts.extend((line[pos:token.start()],_expand(body,active+(name,))))
                pos = end
            return "".join(parts)+line[pos:]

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
                        if m_body.startswith("("):
                            args, end = SvRtlParser.extract_balanced(m_body,0)
                            functions[m_name] = (SvRtlParser.split_top_level(args),m_body[end:].strip())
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

    @classmethod
    def extract_balanced(cls, text: str, open_idx: int, open_ch: str = "(", close_ch: str = ")") -> Tuple[str, int]:
        """Extracts balanced content inside (...) starting at open_idx."""
        if open_idx < 0 or open_idx >= len(text) or text[open_idx] != open_ch:
            raise ValueError(f"Expected '{open_ch}' at index {open_idx}")
        depth = 0
        for token in cls.DELIMITERS.finditer(text,open_idx):
            if token[0] == open_ch:
                depth += 1
            elif token[0] == close_ch:
                depth -= 1
                if depth == 0:
                    return text[open_idx+1:token.start()],token.end()
        raise ValueError(f"Unbalanced {open_ch} at offset {open_idx}")

    DELIMITERS = re.compile(r'"(?:\\.|[^"\\])*"|[][(){};,=]')

    @classmethod
    def spans(cls, text, sep=","):
        start = depth = 0
        tokens = cls.DELIMITERS if sep in (",",";","=") else re.compile(cls.DELIMITERS.pattern+"|"+re.escape(sep))
        for token in tokens.finditer(text):
            ch = token[0]
            if ch in "([{":
                depth += 1
            elif ch in ")]}":
                depth = max(0,depth-1)
            elif ch == sep and not depth:
                yield start,token.start()
                start = token.end()
        yield start,len(text)

    @classmethod
    def split_top_level(cls,text: str,sep: str = ",") -> List[str]:
        if sep not in text:
            return [text.strip()] if text.strip() else []
        return [item for i,j in cls.spans(text,sep) if (item := text[i:j].strip())]

    @classmethod
    def _interfaces(cls, text, header):
        """Flatten non-parameterized, locally declared interface.modport buses."""
        if "." not in header:
            return header, {}
        ports, buses = [], {}
        for item in cls.split_top_level(header):
            m = re.fullmatch(r'(\w+)\s*\.\s*(\w+)\s+(\w+)',item)
            if not m:
                ports.append(item)
                continue
            typ, mode, pin = m.groups()
            decl = re.search(rf'\binterface\s+{typ}\s*(?:\(\s*\))?\s*;(.*?)\bendinterface\b',text,re.S)
            if not decl:
                raise ValueError(f'{item}: include the portless interface declaration before generation')
            body = decl[1]
            mp = re.search(rf'\bmodport\s+{mode}\s*\(([^()]*)\)',body)
            if not mp:
                raise ValueError(f'{item}: missing or unsupported modport')
            signals = {}
            for stmt in body.split(';'):
                if re.match(r'^\s*(?:logic|wire|bit|reg)\b',stmt):
                    for member in cls._parse_ports("input "+stmt,''):
                        signals[member.name] = member
            members = {}
            direction = None
            for field in cls.split_top_level(mp[1]):
                entry = re.fullmatch(r'(?:(input|output)\s+)?(\w+)',field)
                if not entry or not (direction := entry[1] or direction) or entry[2] not in signals:
                    raise ValueError(f'{item}: unsupported member {field}')
                member = signals[entry[2]]
                flat = pin+"__"+member.name
                ports.append(f'{direction} {member.sv_var_type()} {flat} {member.unpacked_dim}')
                members[flat] = member.name
            buses[pin] = (typ,members)
        return ",".join(ports),buses

    @classmethod
    def _infer_top(cls, modules, text, path):
        if not modules:
            raise RuntimeError(f"No module found in {path}. Check -I and -D.")
        if path.stem in modules:
            return path.stem
        if len(modules) == 1:
            return next(iter(modules))
        roots = set(modules)
        for match in re.finditer(r"[A-Za-z_][\w$]*", text):
            if match[0] not in roots:
                continue
            pos = match.end()
            params = re.compile(r"\s*#\s*\(").match(text, pos)
            if params:
                _, pos = cls.extract_balanced(text, params.end()-1)
            if re.compile(r"\s*[A-Za-z_][\w$]*\s*(?:\[[^]]+\]\s*)*\(").match(text, pos):
                roots.remove(match[0])
        if len(roots) == 1:
            return roots.pop()
        raise RuntimeError(f"Cannot infer top in {path}. Use -m <module> to select from: "
                           + ", ".join(modules))

    @classmethod
    def parse_file(
        cls,
        dut_file: pathlib.Path,
        top_module: Optional[str] = None,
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

        # Mask string literals while preserving offsets into the original expressions.
        masked = re.sub(r'"(?:\\.|[^"\\])*"', lambda m: " " * len(m[0]), clean_text)
        modules = {}
        for match in re.finditer(r"\b(?:macro)?module\s+(?:(?:automatic|static)\s+)?([A-Za-z_][\w$]*)", masked):
            name = match[1]
            if name in modules:
                raise RuntimeError(f"Duplicate module '{name}' in {dut_file}")
            modules[name] = match
        if not top_module:
            top_module = cls._infer_top(modules, masked, dut_file)
        mod_match = modules.get(top_module)
        if not mod_match:
            raise RuntimeError(f"Module '{top_module}' not found in '{dut_file}'.")
        end_match = re.compile(r"\bendmodule\b").search(masked, mod_match.end())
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
        port_header_str, interfaces = cls._interfaces(clean_text,port_header_str)
        ports = cls._parse_ports(port_header_str, body_str)

        if len({p.name for p in ports}) != len(ports):
            raise ValueError(f'{dut_file}: duplicate port declaration in {top_module}')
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
        needed = set(re.findall(r'\b\w+\b',ref_blob)) & body_locals.keys()
        todo = list(needed)
        while todo:
            lp = body_locals[todo.pop()]
            extra = set(re.findall(r'\b\w+\b',lp.data_type+' '+lp.default_val)) & body_locals.keys() - needed
            needed.update(extra)
            todo.extend(extra)
        params.extend(bp for bp in body_params if bp.name in needed)

        dut = DutInfo(
            module_name=top_module,
            dut_file=dut_file,
            pkg_imports=pkg_imports, interfaces=interfaces,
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
    @lru_cache(maxsize=512)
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
        if decl_tail.isidentifier():
            return decl_tail, ""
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
                for port in cls._parse_ports(clean_stmt, ""):
                    port_map[port.name] = port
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

        missing = [n for n in ordered_names if n not in port_map]
        if missing or len(ordered_names) != len(header_items):
            raise ValueError(f'Unresolved non-ANSI ports: {missing or header_items}')
        return [port_map[name] for name in ordered_names]

    @classmethod
    def _detect_clk_and_rst(
        cls,
        dut: DutInfo,
        clk_override: Optional[str],
        rst_override: Optional[str],
        rst_pol_override: Optional[str],
    ) -> None:
        members = {field for _,fields in dut.interfaces.values() for field in fields}
        in_ports = [p for p in dut.ports if p.direction == "input" and p.name not in members]
        scalar = {p.name.lower():p.name for p in reversed(in_ports) if p.is_scalar}

        def detect(label, override, names, pattern, fallback):
            pin = override or next((scalar[n] for n in names.split() if n in scalar), None)
            if not pin:
                pin = next((p.name for p in in_ports if p.is_scalar and p.name.lower() in scalar
                            and re.search(pattern,p.name.lower())),fallback)
            present = any(p.name == pin for p in in_ports)
            if not present:
                print(f"[WARN] Using TB-only {label} '{pin}'.", file=sys.stderr)
            return pin,present

        dut.clk_name,dut.has_clk_port = detect("clock",clk_override,
            "clk clk_i i_clk clock aclk pclk hclk sclk sys_clk",r"(?:^|_)(?:clk|clock)(?:$|_)","tb_clk")
        scalar.pop(dut.clk_name.lower(),None)
        dut.rst_name,dut.has_rst_port = detect("reset",rst_override,
            "rst_n rstn reset_n resetn aresetn presetn hresetn rst_ni i_rst_n arst_n srst_n rst reset rst_i i_rst arst srst",
            r"(?:^|_)(?:a?rst|a?reset)n?(?:_[nbil]|i)?$", "tb_rst_n")
        if dut.clk_name == dut.rst_name:
            raise ValueError("Clock and reset must be distinct")

        if rst_pol_override:
            dut.rst_pol = rst_pol_override.lower()
        else:
            rn_low = dut.rst_name.lower()
            is_active_low = (
                rn_low.endswith(("_n", "_b", "_l", "_ni", "_bi", "_li"))
                or any(tok in rn_low for tok in ("rstn", "resetn", "rst_n", "reset_n"))
            )
            dut.rst_pol = "low" if is_active_low else "high"
