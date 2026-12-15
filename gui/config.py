# -*- coding: utf-8 -*-
"""Config persistence for ut_gui (JSON file stored in the UT root directory)."""

import json
from core.model import dut_to_dict
from core.output import STATE
import pathlib
from typing import Any, Dict, Optional

CONFIG_NAME = "ut_gui_config.json"


def default_gui_cfg() -> Dict[str, Any]:
    return {
        "in_cond": "",
        "instrs": [],      # {name, beats, lat, cond}
        "stim": [],        # {sig, typ, val}
        "cases": [],       # {name, kind, custom:[{sig,val}], rm_code}
        "run": {"case": "", "seed": "", "txn_num": ""},
    }


def config_path(out_dir: pathlib.Path) -> pathlib.Path:
    return pathlib.Path(out_dir) / CONFIG_NAME


def load(out_dir: pathlib.Path) -> Optional[Dict[str, Any]]:
    p = config_path(out_dir)
    cfg = json.loads(p.read_text(encoding="utf8")) if p.is_file() else {}
    state = out_dir / STATE
    if state.is_file():
        dut = json.loads(state.read_text(encoding="utf8")).get("dut")
        if dut:
            cfg["dut"] = dut
    if not cfg:
        return None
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
