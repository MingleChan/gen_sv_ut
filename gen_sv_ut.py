#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
gen_sv_ut.py - Pure SystemVerilog (Non-UVM) Unit Test Environment Generator

Fused Engineering Edition:
  - Python 3.12+ standard library ONLY (zero third-party dependencies).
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
import json
import pathlib
import re
import sys
from typing import List, Optional, Tuple

from core import flow
from core.model import DutInfo, PortInfo, ParamInfo
from core.parser import SvPreprocessor, SvRtlParser
from core.generator import UtContextBuilder
from core.template import TemplateEngine
from core.output import STATE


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
    parser.add_argument('--update', action='store_true', help='Preserve user blocks and reject conflicting edits')
    parser.add_argument('--dry-run', action='store_true', help='Show unified diff without writing')
    parser.add_argument('--clear-flow', action='store_true', help='Remove saved flow control assignments')
    for role, direction in flow.ROLES.items():
        parser.add_argument('--'+role.replace('_','-'), help=f'Scalar DUT {direction} for {role}')
    return parser.parse_args(argv)


def _collect_todo_checklist(
    out_dir: pathlib.Path, generated: List[pathlib.Path], contents
) -> Tuple[List[str], List[str]]:
    must_entries: List[str] = []
    opt_entries: List[str] = []
    # Capture any bracket level tag, e.g. [必改], [必改-多拍], [可选], [用户修改];
    # supports both SV/filelist `//` and Makefile `#` comments.
    # A tag containing "必改" routes to MUST-DO, everything else to OPTIONAL.
    todo_re = re.compile(r"(?://|#)\s*TODO\s*\[([^\]]+)\]\s*[:：]\s*(.*)$", re.M)
    for fpath in generated:
        if fpath.suffix not in (".sv", ".f") and fpath.name != "Makefile":
            continue
        rel = fpath.relative_to(out_dir).as_posix()
        text = contents[rel]
        pos = 0
        lineno = 1
        for m in todo_re.finditer(text):
            lineno += text.count("\n",pos,m.start())
            pos = m.start()
            entries = must_entries if "必改" in m[1] else opt_entries
            entries.append(f"  - {rel}:{lineno} -> [{m[1]}] {m[2].strip()}")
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
    if args.update and args.force:
        print("Choose --update or --force",file=sys.stderr)
        return 1
    if out_dir.exists() and not (args.force or args.update or args.dry_run):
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
        state = out_dir/STATE
        old = json.loads(state.read_text(encoding="utf8")) if state.is_file() else {}
        if not dut_info.flow and not args.clear_flow:
            dut_info.flow = old.get("flow",{})
        pins = {p.name:p.direction+" "+p.sv_var_type()+p.unpacked_dim for p in dut_info.ports}
        previous = old.get("ports",{})
        if previous:
            for name in sorted(previous.keys() | pins.keys()):
                if previous.get(name) != pins.get(name):
                    print(f"[PORT] {name}: {previous.get(name)} -> {pins.get(name)}")
        contents = {}
        context, data_context = UtContextBuilder.build(dut_info,lazy=True)
        context["GEN_TIMESTAMP"] = old.get("created",context["GEN_TIMESTAMP"])
        generated = TemplateEngine.render_tree(
            template_dir=tpl_dir,
            out_dir=out_dir,
            context=context,
            data_context=data_context, contents=contents, force=args.force, preview=args.dry_run,
            metadata=dict(created=context["GEN_TIMESTAMP"],ports=pins,flow=dut_info.flow),
        )
    except Exception as exc:
        print(f"[ERROR] Failed to generate UT environment: {exc}", file=sys.stderr)
        return 1

    if args.dry_run:
        return 0
    must_todos, opt_todos = _collect_todo_checklist(out_dir, generated, contents)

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
