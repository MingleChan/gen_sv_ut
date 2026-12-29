"""Independent generated-token size and exact byte parity.

MSVC limits the decoded size of a single literal token. Separating chunks
with function arguments (not adjacent literal concatenation) also avoids
a whole-template aggregate literal limit. Compare each reconstructed body
and order against actual native source files.
"""
from pathlib import Path
import re
import sys

LIMIT = 8192
RAW = re.compile(rb'R"svut_tpl\((.*?)\)svut_tpl"', re.S)
SPACE = re.compile(rb"\s*")

def check(value, why):
    if not value:
        raise AssertionError(why)

def normalize(body):
    return body.replace(b"\r\n", b"\n").replace(b"\r", b"\n")

def skip(raw, cursor):
    return SPACE.match(raw, cursor).end()

def consume(raw, cursor, token):
    cursor = skip(raw, cursor)
    check(raw.startswith(token, cursor), f"expected {token!r} at generated offset {cursor}")
    return cursor + len(token)

def parse(raw):
    literals = list(RAW.finditer(raw))
    check(literals, "generated includes no raw literals")
    largest = max(len(m.group(1)) for m in literals)
    check(largest <= LIMIT, f"oversized embedded literal: {largest} bytes > {LIMIT}")
    # Parse every entry independently; do not assume string concatenation
    # or split on compiler/preprocessor punctuation inside template text.
    entries, cursor = [], skip(raw, 0)
    while cursor < len(raw):
        cursor = consume(raw, cursor, b"{")
        name = RAW.match(raw, skip(raw, cursor))
        check(name is not None, f"missing template-name literal at {cursor}")
        cursor = consume(raw, name.end(), b",")
        cursor = consume(raw, cursor, b"assemble_template")
        cursor = consume(raw, cursor, b"(")
        cursor = consume(raw, cursor, b"{")
        chunks = []
        while True:
            cursor = skip(raw, cursor)
            if raw[cursor:cursor+1] == b"}":
                break
            match = RAW.match(raw, cursor)
            check(match is not None, f"missing template chunk at {cursor}")
            chunk = match.group(1)
            # Each actual C++ source-token chunk must be complete UTF-8.
            chunk.decode("utf-8", errors="strict")
            chunks.append(chunk)
            cursor = consume(raw, match.end(), b",")
        cursor = consume(raw, cursor, b"}")
        cursor = consume(raw, cursor, b")")
        cursor = consume(raw, cursor, b"}")
        cursor = consume(raw, cursor, b",")
        entries.append((name.group(1).decode("utf-8"), b"".join(chunks)))
        cursor = skip(raw, cursor)
    return entries, largest

def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: embedded_template_chunks.py GENERATED_INCLUDE NATIVE_TEMPLATES")
    inc, root = map(Path, sys.argv[1:])
    actual, largest = parse(normalize(inc.read_bytes()))
    expected = sorted((p.relative_to(root).with_suffix("").as_posix(), normalize(p.read_bytes()))
                      for p in root.rglob("*.tpl") if p.is_file())
    check([name for name, _ in actual] == [name for name, _ in expected], "embedded name inventory/order mismatch")
    for (name, body), (_, original) in zip(actual, expected):
        check(body == original, f"embedded byte mismatch: {name} ({len(body)} != {len(original)})")
    print(f"{len(actual)} template bodies exact; {sum(len(b) for _, b in actual)} bytes; largest literal {largest} bytes")

if __name__ == "__main__":
    main()
