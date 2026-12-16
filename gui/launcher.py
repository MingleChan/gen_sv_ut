"""Open a DUT or a generated workspace without requiring a project file."""
import subprocess
import tempfile
import os
import sys
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk
from core.output import STATE
from .config import CONFIG_NAME
from .theme import setup_fonts


def desktop():
    if sys.platform=="win32":
        import ctypes
        ctypes.windll.user32.SetProcessDPIAware()
    return tk.Tk()


def start(parent=None):
    try:
        win = tk.Toplevel(parent) if parent else desktop()
    except tk.TclError as ex:
        print(f"[ERROR] Cannot open display for tkinter: {ex}",file=sys.stderr)
        return 1
    if not parent:
        setup_fonts(win)
    win.title("SV UT   /   打开工程")
    box = ttk.Frame(win,padding=24)
    box.pack(fill='both',expand=True)
    ttk.Label(box,text="SystemVerilog  /  单元验证",style="Badge.TLabel").pack(anchor='w',pady=12)
    def open_path(path,new=False):
        if not path:
            return
        cmd=[sys.executable,str(Path(__file__).resolve().parents[1]/'gen_sv_ut.py'),'-f' if new else '-o',str(path),'--gui']
        # A separate process lets the user keep other workspaces open.
        try:
            errors=tempfile.TemporaryFile()
            proc=subprocess.Popen(cmd,stderr=errors,stdout=subprocess.DEVNULL,env=dict(os.environ,PYTHONUTF8="1"))
        except OSError as ex:
            return messagebox.showerror("启动失败",str(ex),parent=win)
        def wait():
            if proc.poll() is None:
                win.after(150,wait)
            elif proc.returncode:
                errors.seek(0)
                messagebox.showerror("打开失败",errors.read().decode(errors="replace"),parent=win)
                errors.close()
            else:
                errors.close()
                win.destroy()
        win.after(100,wait)
    ttk.Button(box,text="选择 DUT 并生成",style="Primary.TButton",command=lambda:open_path(
        filedialog.askopenfilename(parent=win,filetypes=[("Verilog / SV","*.v *.sv"),("全部","*")]),True)).pack(fill="x",pady=5)
    ttk.Button(box,text="打开已有 UT 工程",command=lambda:open_path(filedialog.askdirectory(parent=win))).pack(fill="x")
    ttk.Label(box,text="当前目录最近使用的工程").pack(anchor='w',pady=(18,6))
    files = sorted([*Path.cwd().glob('*/'+CONFIG_NAME),*Path.cwd().glob('*/'+STATE)],
                   key=lambda f:f.stat().st_mtime,reverse=True)
    for path in list(dict.fromkeys(f.parent for f in files))[:8]:
        ttk.Button(box,text=path.name,width=44,command=lambda p=path:open_path(p)).pack(fill='x',pady=1)
    if not parent:
        win.mainloop()
    return 0
