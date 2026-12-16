"""Background SV change detection. Only the Tk thread owns widgets and live data."""
import copy
import time
from concurrent.futures import ThreadPoolExecutor

from . import sync as S


FIELDS = ("in_cond", "instrs", "stim", "cases")


def read_changes(out, baseline, cache):
    hashes, stats = baseline["file_hashes"], baseline["file_stats"]
    detected = S._detect_disk_changes(out, hashes, stats)
    current, stamps, changed, deleted, _ = detected
    if current.keys() != stamps.keys():
        raise OSError("部分 SV 文件暂时无法读取")
    if not changed and not deleted:
        return None, stamps, []
    # Let temporary rename/write sequences settle. Never publish a mixed snapshot.
    time.sleep(0.25)
    candidate = dict(baseline)
    for key in ("gui", "sync_meta"):
        candidate[key] = copy.deepcopy(baseline[key])
    messages = S.sync_from_code(out, candidate, detected=detected, cache=cache)
    if stamps != {rel: S._file_stat_sig(fp) for rel, fp in S._iter_sv_files(out)}:
        return None, stats, []
    return candidate, stamps, messages


class LiveSync:
    interval = 1500

    def __init__(self, app):
        self.app = app
        self.pool = ThreadPoolExecutor(max_workers=1)
        self.cache = {}
        self.job = None
        self.manual = False
        self.notice = ""
        self.blocked = False
        self.timer = app.root.after(self.interval, self.poll)

    def close(self):
        self.app.root.after_cancel(self.timer)
        self.pool.shutdown(wait=False)

    def request(self):
        for table in self.app.tables:
            table.finish()
        if self.busy():
            self.app.log("编辑窗口关闭或任务结束后将同步代码")
        self.manual = True
        if not self.job:
            self.app.root.after_cancel(self.timer)
            self.poll()

    def notify(self, message):
        if message != self.notice:
            self.notice = message
            if message:
                self.app.log(message)
            self.app.sync_button.configure(text="待同步" if message else "同步代码")

    def busy(self):
        a = self.app
        # Tk's native dialogs (e.g. .__tk__messagebox) have no Python
        # widget. grab_current() tries to resolve the name and raises KeyError.
        return bool(a.runner.proc or a.popups._popups or a.root.tk.call("grab", "current", a.root._w)
                    or any(t.editor for t in a.tables))

    def poll(self):
        a = self.app
        if not self.job:
            if self.blocked and not self.manual and (a.gui.get("draft") or a.history[-1] != a.saved):
                self.timer = a.root.after(self.interval, self.poll)
                return
            if self.busy():
                self.timer = a.root.after(500, self.poll)
                return
            # These snapshots are replaced on save/generation. Do not access Tk
            # or traverse any live table in the no-change path.
            self.saved = a.saved
            self.hashes = a.cfg["file_hashes"]
            self.blocked = False
            base = dict(a.cfg, gui=dict(zip(FIELDS, self.saved), draft=a.gui.get("draft")))
            self.job = self.pool.submit(read_changes, a.out_dir, base, self.cache)
        if not self.job.done():
            self.timer = a.root.after(120, self.poll)
            return
        try:
            candidate, stats, messages = self.job.result()
            if self.saved is a.saved and self.hashes is a.cfg["file_hashes"]:
                if candidate is None:
                    a.cfg["file_stats"] = stats
                    self.notify("")
                    if self.manual:
                        a.log("代码未变化")
                elif not self.busy():
                    self.apply(candidate, messages)
        except Exception as exc:
            self.notify(f"同步失败，将重试。{exc}")
        finally:
            self.manual = False
            self.job = None
            self.timer = a.root.after(self.interval, self.poll)

    def apply(self, candidate, messages):
        from tkinter import messagebox
        a = self.app
        incoming = [candidate["gui"][key] for key in FIELDS]
        changed = [i for i, value in enumerate(incoming) if value != a.saved[i]]
        before = {i: a.tables[i-1].get_data() if i else a.in_cond.get() for i in changed}
        conflicts = [i for i in changed if before[i] != a.saved[i] or a.gui.get("draft")]
        if conflicts:
            names = "、".join(("采样条件", "指令时序", "随机激励", "测试用例")[i] for i in conflicts)
            self.notify(f"{names} 有本地修改，已暂停自动同步。点击“待同步”核对。")
            if not self.manual or not messagebox.askyesno(
                    "同步代码", f"用磁盘内容替换以下项目中的冲突修改？\n{names}\n取消将保留当前编辑。",
                    parent=a.root):
                self.blocked = True
                return
        self.notify("")
        a.loading = True
        try:
            for i in changed:
                if i == 0:
                    a.in_cond.set(incoming[i])
                else:
                    a.tables[i-1].sync_data(before[i], incoming[i])
                a.gui[FIELDS[i]] = incoming[i]
            for key in ("sync_meta", "sync_version", "generated_tcs", "file_stats", "file_hashes"):
                if key in candidate:
                    a.cfg[key] = candidate[key]
            a.built = None
            a.saved = incoming
            if 3 in changed:
                cases = a._case_tc_names()
                a.cb_run.configure(values=cases)
                if a.run_case.get() not in cases:
                    a.run_case.set("tc_sanity")
        finally:
            a.loading = False
        if changed:
            # Keep undo for unrelated local edits without restoring stale SV data.
            for state in a.history + a.future:
                for i in changed:
                    state[i] = incoming[i]
            for stack in (a.history, a.future):
                stack[:] = [s for i, s in enumerate(stack) if not i or s != stack[i-1]]
            a.run_state = "草稿已保存，待生成" if a.gui.get("draft") else "已同步代码"
            a.check()
            if a.tabs.index("current") == 0:
                a.refresh_ports()
        for message in messages or ["已同步代码"]:
            a.log(message)
