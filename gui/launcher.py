"""Choose, prepare and open a UT workspace. Only a new window needs a new process."""
import os
import subprocess
import sys
import tkinter as tk
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

from core.output import STATE
from . import config
from .dialogs import place_dialog
from .theme import PAL, setup_fonts


def desktop():
    if sys.platform == "win32":
        import ctypes
        ctypes.windll.user32.SetProcessDPIAware()
    return tk.Tk()


def open_new_window(out):
    script = Path(__file__).resolve().parents[1] / "gen_sv_ut.py"
    subprocess.Popen([sys.executable, str(script), "--gui", "-o", str(out)],
                     env=dict(os.environ, PYTHONUTF8="1"))


def prepare(path, dut_info=None, *, generate=False, new_window=False):
    """Run generation, config loading and source synchronization off the Tk thread."""
    from .app import sync_project
    if generate:
        import gen_sv_ut
        args = gen_sv_ut.parse_cli_args(["-f", str(path)])
        path, dut_info, *_ = gen_sv_ut.generate(args)
    out = Path(path).resolve()
    if new_window:
        open_new_window(out)
        return None
    if not out.is_dir():
        raise ValueError(f"项目目录不存在\n{out}")
    cfg = config.load(out)
    if dut_info is not None:
        cfg = cfg or {"gui": config.default_gui_cfg()}
        cfg["dut"] = config.dut_to_dict(dut_info)
    if not cfg or not cfg.get("dut"):
        raise ValueError(f"未找到 DUT 信息，请选择已生成的 UT 项目根目录。\n{out}")
    return out, cfg, sync_project(out, cfg)


def load_project(root, path, *, dut_info=None, generate=False, picker=None, new_window=False):
    if not path or getattr(root, "project_loading", False):
        return
    previous = getattr(root, "current_app", None)
    root.project_loading = True
    if picker is not None:
        root.withdraw()
    win = tk.Toplevel(root)
    win.withdraw()
    win.title("加载项目")
    win.resizable(False, False)
    win.protocol("WM_DELETE_WINDOW", lambda: None)
    box = ttk.Frame(win, style="Card.TFrame", padding=(24, 20))
    box.pack(fill="both", expand=True)
    status = ttk.Label(box, text="正在生成验证环境…" if generate else "正在读取项目并同步代码…",
                       style="CardTitle.TLabel")
    status.pack(anchor="w")
    ttk.Label(box, text=str(path), style="CardMuted.TLabel", wraplength=410).pack(anchor="w", pady=(4, 14))
    ttk.Style(root).configure("Loading.Horizontal.TProgressbar", background=PAL["primary"],
                              lightcolor=PAL["primary"], darkcolor=PAL["primary"],
                              troughcolor=PAL["head"], bordercolor=PAL["border"], thickness=9)
    bar = ttk.Progressbar(box, mode="indeterminate", length=410, style="Loading.Horizontal.TProgressbar")
    bar.pack(fill="x")
    place_dialog(win, root)
    win.grab_set()
    win.focus_set()
    bar.start(12)
    pool = ThreadPoolExecutor(max_workers=1)
    job = pool.submit(prepare, path, dut_info, generate=generate, new_window=new_window)
    pool.shutdown(wait=False)

    def dismiss():
        bar.stop()
        win.destroy()
        root.project_loading = False

    def finish():
        if not job.done():
            win.after(25, finish)
            return
        replacement = None
        try:
            prepared = job.result()
            if new_window:
                dismiss()
                return
            from .app import App
            out, cfg, messages = prepared
            status.configure(text="正在构建工作台…")
            win.update_idletasks()
            replacement = App(root, out, cfg, messages=messages, staged=True)
            if previous and not previous.save_before_close():
                raise OSError("当前项目保存失败，已取消切换。请检查文件权限后重试。")
        except Exception as exc:
            if replacement:
                replacement.view.destroy()
            dismiss()
            if picker is not None:
                root.deiconify()
            messagebox.showerror("打开项目失败", str(exc), parent=root)
            if not previous and picker is None:
                print(f"[ERROR] {exc}", file=sys.stderr)
                root.exit_code = 1
                root.destroy()
            return
        if previous:
            previous.view.destroy()
            # Close any remaining read-only source, search or diff windows.
            for child in root.winfo_children():
                if isinstance(child, tk.Toplevel) and child is not win:
                    child.destroy()
        if picker is not None:
            picker.destroy()
        replacement.mount()
        dismiss()
        if not previous:
            root.deiconify()
        root.focus_set()
        config.remember_project(out)

    win.after(25, finish)


def choose_window(app, path):
    win = tk.Toplevel(app.root)
    win.withdraw()
    win.title("打开项目")
    box = ttk.Frame(win, style="Card.TFrame", padding=18)
    box.pack(fill="both", expand=True)
    ttk.Label(box, text="在哪里打开项目？", style="CardTitle.TLabel").pack(anchor="w")
    ttk.Label(box, text=str(path), style="CardMuted.TLabel", wraplength=450).pack(anchor="w", pady=6)
    note = "使用当前窗口将保存当前项目草稿并关闭相关编辑器。"
    if app.runner.proc or app.retries:
        note += "\n同时将停止当前项目正在执行的任务。"
    ttk.Label(box, text=note, style="Card.TLabel").pack(anchor="w")
    buttons = ttk.Frame(box, style="Card.TFrame")
    buttons.pack(fill="x", pady=(18, 0))
    result = None

    def choose(value):
        nonlocal result
        result = value
        win.destroy()

    for text, value in (("在当前窗口打开", "current"), ("在新窗口打开", "new"), ("取消", None)):
        ttk.Button(buttons, text=text, command=lambda v=value: choose(v),
                   style="Primary.TButton" if value == "current" else "TButton").pack(side="left", padx=4)
    place_dialog(win, app.root, modal=True)
    win.focus_set()
    win.wait_window()
    return result


def switch_project(app, path, *, generate=False):
    if not path or getattr(app.root, "project_loading", False):
        return
    try:
        out = Path(path).resolve()
        if out == app.out_dir.resolve():
            app.root.lift()
            return
        if not generate and not any((out / name).is_file() for name in (STATE, config.CONFIG_NAME)):
            raise ValueError(f"请选择包含 {STATE} 或 {config.CONFIG_NAME} 的项目目录。\n{out}")
        choice = choose_window(app, out)
        if choice == "new" and not generate:
            open_new_window(out)
        elif choice in ("current", "new"):
            load_project(app.root, out, generate=generate, new_window=choice == "new")
    except (OSError, ValueError) as exc:
        messagebox.showerror("打开项目失败", str(exc), parent=app.root)


def select_dut(root):
    return filedialog.askopenfilename(parent=root, title="选择 DUT 并生成",
                                      filetypes=[("Verilog / SV", "*.v *.sv"), ("全部", "*")])


def project_menu(parent, app, toggle):
    def browse():
        path = filedialog.askdirectory(parent=app.root, title="打开项目", initialdir=app.out_dir.parent)
        switch_project(app, path)

    button = ttk.Menubutton(parent, text="菜单", width=5, style="Project.TMenubutton")
    button.pack(side="left", padx=3)
    menu = tk.Menu(button, tearoff=False)
    button.configure(menu=menu)
    recent = tk.Menu(menu, tearoff=False)

    def refresh():
        for widget in (menu, recent):
            widget.configure(background=PAL["card"], foreground=PAL["fg"], activebackground=PAL["primary"],
                             activeforeground="white", disabledforeground=PAL["muted"])
        recent.delete(0, "end")
        for path in config.recent_projects():
            current = path == app.out_dir
            recent.add_command(label=f"{path.name}    {path}" + ("    (当前)" if current else ""),
                               state="disabled" if current else "normal", command=lambda p=path: switch_project(app, p))
        if recent.index("end") is None:
            recent.add_command(label="暂无最近项目", state="disabled")

    menu.configure(postcommand=refresh)
    menu.add_command(label="打开项目…", accelerator="Ctrl+O", command=browse)
    menu.add_cascade(label="最近项目", menu=recent)
    menu.add_command(label="选择 DUT 并生成…", command=lambda: switch_project(app, select_dut(app.root), generate=True))
    menu.add_separator()
    menu.add_command(label="保存草稿", accelerator="Ctrl+S", command=app.save_config)
    menu.add_command(label="显示或隐藏侧栏", accelerator="Ctrl+B", command=toggle)
    menu.add_separator()
    menu.add_command(label="关闭窗口", command=app.on_close)
    app.window_actions["<Control-o>"] = lambda _: browse()


def picker_projects():
    # Keep discovery of projects in the working directory on a first launch.
    paths = config.recent_projects()
    if paths:
        return "最近项目", paths
    try:
        files = sorted((f for name in (config.CONFIG_NAME, STATE) for f in Path.cwd().glob("*/"+name)),
                       key=lambda f: f.stat().st_mtime, reverse=True)
    except OSError:
        files = []
    return "当前目录下的项目", list(dict.fromkeys(f.parent for f in files))[:8]


def show_picker(root):
    root.title("SV UT   /   打开项目")
    box = ttk.Frame(root, padding=24)
    box.pack(fill="both", expand=True)
    ttk.Label(box, text="SystemVerilog  /  单元验证", style="Badge.TLabel").pack(anchor="w", pady=12)

    def browse(dut=False):
        if dut:
            path = select_dut(root)
        else:
            path = filedialog.askdirectory(parent=root, title="打开项目")
        load_project(root, path, generate=dut, picker=box)

    ttk.Button(box, text="选择 DUT 并生成", style="Primary.TButton", command=lambda: browse(True)).pack(fill="x", pady=5)
    ttk.Button(box, text="打开已有 UT 工程", command=browse).pack(fill="x")
    heading, projects = picker_projects()
    if projects:
        ttk.Label(box, text=heading).pack(anchor="w", pady=(18, 6))
    for path in projects:
        ttk.Button(box, text=f"{path.name}    {path.parent}", width=52,
                   command=lambda p=path: load_project(root, p, picker=box)).pack(fill="x", pady=1)
    root.deiconify()


def start(out_dir=None, dut_info=None):
    try:
        root = desktop()
    except tk.TclError as exc:
        print(f"[ERROR] Cannot open display for tkinter: {exc}", file=sys.stderr)
        return 1
    root.withdraw()
    setup_fonts(root)
    if out_dir is None:
        show_picker(root)
    else:
        load_project(root, out_dir, dut_info=dut_info)
    root.mainloop()
    return getattr(root, "exit_code", 0)
