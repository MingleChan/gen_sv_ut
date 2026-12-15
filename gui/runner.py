# -*- coding: utf-8 -*-
"""Background `make` runner with thread-safe output streaming into the GUI."""

import pathlib
import queue
import re
import subprocess
import threading
import tkinter as tk
from tkinter import messagebox
from typing import Callable, Optional


class MakeRunner:
    def __init__(
        self,
        root: tk.Tk,
        log_fn: Callable[[str], None],
        term_fn: Callable[[str], None],
        on_busy: Callable[[bool], None],
    ):
        self.root = root
        self.log_fn = log_fn
        self.term_fn = term_fn
        self.on_busy = on_busy
        self.proc: Optional[subprocess.Popen] = None
        self._outq: "queue.Queue[str]" = queue.Queue()
        self._after_id: Optional[str] = None
        self._stopped = False
        self._schedule()

    def _schedule(self):
        if self._stopped:
            return
        if self._after_id is not None:
            try:
                self.root.after_cancel(self._after_id)
            except tk.TclError:
                pass
        self._after_id = self.root.after(80, self._pump)

    def start(self, out_dir: pathlib.Path, target: str, tc: str, seed: str, txn_num: str, mode="debug", stall="0"):
        tc, seed, txn_num = tc.strip(), seed.strip(), txn_num.strip()
        if not tc:
            messagebox.showwarning("提示", "请先选择用例", parent=self.root)
            return
        if seed and not re.fullmatch(r"\d+", seed):
            messagebox.showwarning("提示", "随机种子必须是整数", parent=self.root)
            return
        if target == "all" and txn_num and not re.fullmatch(r"[1-9]\d*", txn_num):
            messagebox.showwarning("提示", "激励笔数必须是正整数", parent=self.root)
            return
        sim = out_dir / "sim"
        if not sim.is_dir():
            messagebox.showerror("错误", f"目录不存在: {sim}", parent=self.root)
            return
        if target == "all" and self.proc is not None:
            messagebox.showinfo("提示", "上一次编译运行尚未结束", parent=self.root)
            return

        if not re.fullmatch(r"[0-9]{1,3}",stall) or int(stall)>100:
            messagebox.showwarning("提示","反压百分比范围为 0 到 100",parent=self.root)
            return
        cmd = ["make", target, f"TC={tc}", f"MODE={mode}", f"EXTRA_ARGS=+STALL_PCT={stall}"]
        if seed:
            cmd.append(f"SEED={seed}")
        if target == "all" and txn_num:
            cmd.append(f"TXN_NUM={txn_num}")
        shown = " ".join(cmd)
        self.log_fn(f"执行: {shown} (cwd={sim})")
        self.term_fn(f"\n$ {shown}\n")
        try:
            proc = subprocess.Popen(
                cmd, cwd=str(sim), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                stdin=subprocess.DEVNULL, universal_newlines=True, encoding="utf-8", errors="replace",
            )
        except OSError as ex:
            self.term_fn(f"[ERROR] 无法启动 make: {ex}\n")
            self.log_fn(f"执行失败: {ex}")
            return
        if target == "all":
            self.proc = proc
            self.on_busy(True)

        def reader():
            for line in proc.stdout:
                self._outq.put(line)
            rc = proc.wait()
            self._outq.put(f"\0DONE:{target}:{rc}")
        threading.Thread(target=reader, daemon=True).start()

    def _pump(self):
        self._after_id = None
        if self._stopped:
            return
        try:
            n = 0
            while n < 500:
                s = self._outq.get_nowait()
                n += 1
                if s.startswith("\0DONE:"):
                    _, target, rc = s.split(":")
                    self.term_fn(f"[make {target} 结束, 返回码 {rc}]\n")
                    self.log_fn(f"make {target} 结束, 返回码 {rc}")
                    if target == "all":
                        self.proc = None
                        self.on_busy(False)
                else:
                    self.term_fn(s)
        except queue.Empty:
            pass
        self._schedule()

    def stop(self):
        self._stopped = True
        if self._after_id is not None:
            try:
                self.root.after_cancel(self._after_id)
            except tk.TclError:
                pass
            self._after_id = None
        if self.proc is not None:
            try:
                self.proc.terminate()
            except OSError:
                pass
            self.proc = None
