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

    VAR_RE = re.compile(r"@@(\w+)(?:\.(\w+))?@@")
    BLOCK_TOKEN_RE = re.compile(r"@@(FOR\s+\w+\s+IN\s+\w+|ENDFOR|IF(?:NOT)?\s+[\w.]+|ENDIF)@@")
    LEFTOVER_RE = re.compile(r"@@[\w.\s]+@@")

    @classmethod
    def _blocks(cls,text):
        """Match nested blocks once, regardless of the number of loop iterations."""
        stack, body, pos = [], [], 0
        for match in cls.BLOCK_TOKEN_RE.finditer(text):
            body.append(text[pos:match.start()])
            pos = match.end()
            op,*args = match[1].split()
            if op.startswith("END"):
                if not stack or op != stack[-1][0]:
                    raise RuntimeError(f"Unexpected {op} at offset {match.start()}")
                _,body = stack.pop()
            else:
                child = []
                body.append((op,args,child))
                stack.append(("ENDFOR" if op == "FOR" else "ENDIF",body))
                body = child
        if stack:
            raise RuntimeError(f"Missing {stack[-1][0]}")
        body.append(text[pos:])
        return body

    @classmethod
    def _render(cls,nodes,scope,data):
        def scalar(m):
            value = scope.get(m[1],m[0])
            if m[2]:
                value = value.get(m[2],m[0]) if isinstance(value,dict) else m[0]
            return m[0] if isinstance(value,(list,dict)) else str(value)
        for node in nodes:
            if isinstance(node,str):
                yield cls.VAR_RE.sub(scalar,node)
                continue
            op,args,child = node
            if op == "FOR":
                for item in data.get(args[2]) or ():
                    yield from cls._render(child,scope | {args[0]:item},data)
            else:
                key,_,attr = args[0].partition(".")
                value = scope.get(key)
                if attr:
                    value = value.get(attr) if isinstance(value,dict) else None
                if bool(value) == (op == "IF"):
                    yield from cls._render(child,scope,data)

    @classmethod
    def render_text(
        cls,
        template_text: str,
        context: Dict[str, str],
        src_path: pathlib.Path,
        data_context: Optional[Dict[str, Any]] = None,
    ) -> str:
        data = data_context or {}
        nodes = cls._blocks(template_text)
        rendered = "".join(cls._render(nodes, data | context, data))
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
        if callable(data_context):
            needs_data = any(cls.BLOCK_TOKEN_RE.search(raw) or
                             any(m[1] not in context for m in cls.VAR_RE.finditer(raw))
                             for _,raw in sources.values())
            data_context = data_context() if needs_data else {}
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
