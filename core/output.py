"""Plan the full write before touching a project. Preserve hand edits or stop."""
import difflib
import hashlib
import json
import re
import tempfile
from pathlib import Path

STATE = '.ut-state.json'
REGION = re.compile(r'(?m)^ *// USER_CODE_BEGIN: (\w+)\n([\s\S]*?)^ *// USER_CODE_END: \1 *$')


def require_legacy_config(cfg):
    if not isinstance(cfg, dict):
        raise ValueError("Invalid workbench configuration")
    version = cfg.get("sync_version", 0)
    if type(version) is not int or version < 0:
        raise ValueError("Invalid workbench schema version")
    if version > 4 or "layout" in cfg:
        raise ValueError("Unsupported newer workbench schema; Python writes are disabled")


def _unique_config_items(pairs):
    obj = {}
    for key, value in pairs:
        if key in obj:
            raise ValueError(f"Duplicate workbench configuration key: {key}")
        obj[key] = value
    return obj


def read_legacy_config(root):
    path = Path(root) / "ut_gui_config.json"
    if path.is_symlink():
        raise ValueError("Unsafe workbench configuration link")
    if path.exists() and not path.is_file():
        raise ValueError("Expected workbench configuration file")
    cfg = json.loads(path.read_text(encoding="utf-8-sig"),
                     object_pairs_hook=_unique_config_items) if path.is_file() else {}
    require_legacy_config(cfg)
    return cfg


def digest(text):
    return hashlib.sha256(text.encode()).hexdigest()


def merge(name, old, new, baseline):
    if old == new or digest(old) == baseline:
        return new
    if digest(new) == baseline:
        return old
    # Only reapply edits contained entirely in named blocks.
    def overlay(source, target):
        src = REGION.findall(source)
        dst = REGION.findall(target)
        if len(dict(src)) != len(src) or dict(src).keys() != dict(dst).keys():
            raise ValueError(f'{name}: conflicting user regions')
        bodies = dict(src)
        return REGION.sub(lambda m: m[0][:m.start(2)-m.start()] + bodies[m[1]]
                          + m[0][m.end(2)-m.start():], target)
    if digest(overlay(new, old)) != baseline:
        raise ValueError(f'{name}: local edits conflict with regeneration. Review --force --dry-run')
    return overlay(old, new)


def commit(root, changes, *, backup=True):
    if not changes:
        return
    root = Path(root)
    read_legacy_config(root)
    if (metadata := changes.get("ut_gui_config.json")) is not None:
        require_legacy_config(json.loads(metadata, object_pairs_hook=_unique_config_items))
    for key in changes:
        if Path(key).anchor or '..' in Path(key).parts:
            raise ValueError(f'Unsafe relative path {key}')
    if not root.exists():
        root.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=root.parent, ignore_cleanup_errors=True) as temp:
            staged = Path(temp)/'project'
            for key, text in changes.items():
                path = staged/key
                path.parent.mkdir(parents=True,exist_ok=True)
                path.write_text(text,encoding='utf8',newline='\n')
            staged.rename(root)
        return
    with tempfile.TemporaryDirectory(dir=root) as temp:
        staged = Path(temp)
        previous = Path(tempfile.mkdtemp(prefix='.ut-backup-',dir=root)) if backup else staged/'old'
        for key, text in changes.items():
            target = root/key
            if not target.resolve().is_relative_to(root.resolve()) or target.is_symlink():
                raise ValueError(f'Unsafe target {target}')
            if target.exists() and not target.is_file():
                raise ValueError(f'Expected a file: {target}')
            if text is None:
                continue
            path = staged/'new'/key
            path.parent.mkdir(parents=True,exist_ok=True)
            path.write_text(text,encoding='utf8',newline='\n')
        done = []
        try:
            for key in changes:
                target, original = root/key, previous/key
                target.parent.mkdir(parents=True,exist_ok=True)
                if target.exists():
                    original.parent.mkdir(parents=True,exist_ok=True)
                    target.replace(original)
                done.append((target,original))
                if changes[key] is not None:
                    (staged/'new'/key).replace(target)
        except BaseException:
            for target, original in reversed(done):
                if original.exists():
                    original.replace(target)
                else:
                    target.unlink(missing_ok=True)
            raise
        if backup:
            print(f'[INFO] Backup: {previous}')


def publish(root, files, metadata, *, force=False, preview=False):
    read_legacy_config(root)
    state = root/STATE
    before = json.loads(state.read_text(encoding='utf8')) if state.is_file() else {}
    hashes = {k:digest(v) for k,v in files.items()}
    existing = root.exists()
    changes = {}
    for key,new in files.items():
        path = root/key
        old = path.read_text(encoding='utf8') if existing and path.is_file() else None
        if old is not None and not force:
            new = files[key] = merge(key,old,new,before.get('files',{}).get(key))
        if new != old:
            changes[key] = new
            if preview:
                print(''.join(difflib.unified_diff((old or '').splitlines(True),new.splitlines(True),
                                                   'old/'+key,'new/'+key)))
    after = dict(metadata,files=hashes)
    if before != after:
        changes[STATE] = json.dumps(after,ensure_ascii=False,indent=2)
    if not preview:
        commit(root,changes)
    print(f"[INFO] {'Preview' if preview else 'Written'}: {len(changes)} files")
