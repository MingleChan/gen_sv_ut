# -*- coding: utf-8 -*-
"""Config persistence for ut_gui (JSON file stored in the UT root directory)."""

import json
import pathlib
from typing import Any, Dict, Optional

CONFIG_NAME = "ut_gui_config.json"


def default_gui_cfg() -> Dict[str, Any]:
    return {
        "in_cond": "",
        "flow": {},
        "instrs": [],      # {name, beats, lat, cond}
        "stim": [],        # {sig, typ, val}
        "cases": [],       # {name, kind, custom:[{sig,val}], rm_code}
        "run": {"case": "", "seed": "", "txn_num": ""},
    }


def _port_text(p) -> str:
    parts = [p.direction, p.data_type or "logic"]
    if p.is_signed:
        parts.append("signed")
    if p.packed_dim:
        parts.append(p.packed_dim)
    parts.append(p.name)
    if p.unpacked_dim:
        parts.append(p.unpacked_dim)
    return " ".join(parts)


def dut_to_dict(d) -> Dict[str, Any]:
    """Convert gen_sv_ut.DutInfo into a JSON-serialisable dict (duck-typed, no import)."""
    return {
        "module": d.module_name,
        "dut_file": str(pathlib.Path(d.dut_file).resolve()),
        "clk_name": d.clk_name,
        "has_clk_port": bool(d.has_clk_port),
        "rst_name": d.rst_name,
        "has_rst_port": bool(d.has_rst_port),
        "params": [
            {"kind": p.param_kind, "name": p.name, "text": p.decl_str(False)}
            for p in d.params
        ],
        "ports": [{"name": p.name, "direction": p.direction, "text": _port_text(p), "scalar":p.is_scalar} for p in d.ports],
    }


def config_path(out_dir: pathlib.Path) -> pathlib.Path:
    return pathlib.Path(out_dir) / CONFIG_NAME


def load(out_dir: pathlib.Path) -> Optional[Dict[str, Any]]:
    p = config_path(out_dir)
    if not p.is_file():
        return None
    with open(p, "r", encoding="utf-8") as f:
        cfg = json.load(f)
    base = default_gui_cfg()
    gui = cfg.get("gui", {})
    for k, v in base.items():
        gui.setdefault(k, v)
    cfg["gui"] = gui
    cfg.setdefault("generated_tcs", [])
    cfg.setdefault("file_hashes", {})
    cfg.setdefault("file_stats", {})
    cfg.setdefault("sync_meta", {})
    cfg.setdefault("sync_version", 0)
    return cfg


def save(out_dir: pathlib.Path, cfg: Dict[str, Any]) -> None:
    from core.output import commit
    text = json.dumps(cfg, ensure_ascii=False, indent=2)
    path = config_path(out_dir)
    if not path.exists() or path.read_text(encoding="utf8") != text:
        commit(out_dir, {CONFIG_NAME:text}, backup=False)
