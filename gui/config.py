# -*- coding: utf-8 -*-
"""Config persistence for ut_gui (JSON file stored in the UT root directory)."""

import json
from core.model import dut_to_dict
from core.output import STATE, read_legacy_config, require_legacy_config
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
    cfg = read_legacy_config(out_dir)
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
    require_legacy_config(cfg)
    read_legacy_config(out_dir)
    text = json.dumps(cfg, ensure_ascii=False, indent=2)
    path = config_path(out_dir)
    if not path.exists() or path.read_text(encoding="utf8") != text:
        commit(out_dir, {CONFIG_NAME:text}, backup=False)


def recent_path():
    """User-specific history, separate from generated and versioned project files."""
    import os
    base = os.environ.get("APPDATA" if os.name == "nt" else "XDG_CONFIG_HOME")
    return (pathlib.Path(base) if base else pathlib.Path.home()/".config") / "gen_sv_ut" / "recent.json"


def recent_projects():
    try:
        items = json.loads(recent_path().read_text(encoding="utf8"))
    except (OSError, ValueError):
        return []
    if not isinstance(items, list):
        return []
    paths = (pathlib.Path(item) for item in items if isinstance(item, str) and item)
    return list(dict.fromkeys(p for p in paths if p.is_absolute()))[:8]


def remember_project(out_dir):
    """Only record successful opens. A read-only settings directory is harmless."""
    import tempfile
    tmp = None
    try:
        path = recent_path()
        paths = list(dict.fromkeys([out_dir.resolve(), *recent_projects()]))[:8]
        path.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=path.parent, delete=False, mode="w", encoding="utf8") as f:
            tmp = pathlib.Path(f.name)
            json.dump(list(map(str, paths)), f, ensure_ascii=False)
        tmp.replace(path)
    except OSError:
        if tmp:
            try:
                tmp.unlink(missing_ok=True)
            except OSError:
                pass
