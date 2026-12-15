import pathlib
import re
from functools import lru_cache
from typing import Any, Dict, List, Optional, Tuple

from .output import publish


@lru_cache(maxsize=128)
def _source(path, mtime, size):
    return path.read_text(encoding="utf8")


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
                cond_val = bool(raw_val)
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
        if not cls.BLOCK_TOKEN_RE.search(template_text):
            def scalar(m):
                key = m[1]
                value = context.get(key, (data_context or {}).get(key, m[0]))
                return m[0] if m[2] or isinstance(value,(list,dict)) else str(value)
            rendered = cls.VAR_RE.sub(scalar, template_text)
        else:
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
        *, metadata=None, force=True, preview=False, contents=None,
    ) -> List[pathlib.Path]:
        if not template_dir.is_dir():
            raise FileNotFoundError(f"Template directory not found: '{template_dir}'")

        tpl_files = sorted(template_dir.rglob("*.tpl"))
        if not tpl_files:
            raise RuntimeError(f"No '*.tpl' files found under '{template_dir}'")

        files = {} if contents is None else contents
        sources = {}
        for path in tpl_files:
            stat = path.stat()
            raw = _source(path,stat.st_mtime_ns,stat.st_size)
            key = path.relative_to(template_dir).with_suffix("").as_posix()
            sources[key] = (path,raw)
        # The CLI transfers ownership. Release large generated fragments after last use.
        last = {m[1]:key for key,(_,raw) in sources.items() for m in re.finditer(r"@@(?:IF(?:NOT)?\s+)?(\w+)@@",raw)}
        for key,(path,raw) in sources.items():
            files[key] = cls.render_text(raw,context,path,data_context)
            if contents is not None:
                for name in tuple(context):
                    if last.get(name) == key and len(context[name]) > 512:
                        del context[name]
        publish(out_dir, files, metadata or {}, force=force, preview=preview)
        return [out_dir/key for key in files]
