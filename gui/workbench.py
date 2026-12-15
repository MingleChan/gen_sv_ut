"""Views backed by the live editor rows. No separate project settings."""
import re
import tkinter as tk
from tkinter import ttk

from . import patcher as P
from .theme import PAL


def table(parent, columns, height=8):
    frame = ttk.Frame(parent)
    frame.pack(fill="both", expand=True)
    tree = ttk.Treeview(frame, columns=tuple(columns), show="headings", height=height)
    for key, width in columns.items():
        tree.heading(key, text=key, anchor="w")
        tree.column(key, width=width, minwidth=width//2)
    scroll = ttk.Scrollbar(frame, command=tree.yview)
    horizontal = ttk.Scrollbar(frame, orient="horizontal", command=tree.xview)
    horizontal.pack(side="bottom",fill="x")
    tree.configure(yscrollcommand=scroll.set,xscrollcommand=horizontal.set)
    scroll.pack(side="right", fill="y")
    tree.pack(fill="both", expand=True)
    return tree


def role(name):
    for pattern, label in [('vld|valid', '采样候选'), ('op|opcode|cmd', '指令'),
                           ('addr|address', '地址'), ('cfg|config', '配置'), ('data|din|dout', '数据')]:
        if re.search(rf'(^|_)({pattern})(_|$)', name, re.I):
            return label
    return ''


def ports(app, page):
    d = app.dut
    head = ttk.Frame(page)
    head.pack(fill="x", pady=6)
    ttk.Label(head, text=f"{len(d['ports'])} 个端口   /   {len(d['params'])} 个参数     "
              f"CLK   {d['clk_name']}     RST   {d['rst_name']}", style="Badge.TLabel").pack(side="left")
    query = tk.StringVar()
    search = ttk.Entry(head, textvariable=query, width=24)
    search.pack(side="right")
    ttk.Label(head, text="搜索   Ctrl+F  ").pack(side="right")
    bar = ttk.Frame(page)
    bar.pack(side="bottom", fill="x", pady=5)
    tree = table(page, {"名称":240, "方向":90, "维度 / 参数值":150, "用途建议":115, "声明":360})
    rows = [(p['name'], '参数', app._param_val(p), '', p['text']) for p in d['params']]
    rows += [(p['name'], p['direction'], app._port_width(p),
              role(p['name']) if p['name'] in app.all_sigs else '时钟 / 复位', p['text']) for p in d['ports']]

    def display(*_):
        tree.delete(*tree.get_children())
        needle = query.get().lower()
        for row in rows:
            if needle in ' '.join(row).lower():
                tree.insert('', 'end', values=row)

    def sort(col, reverse=False):
        rows.sort(key=lambda r: r[col].lower(), reverse=reverse)
        tree.heading(col, command=lambda: sort(col, not reverse))
        display()

    for i, key in enumerate(tree['columns']):
        tree.heading(key, command=lambda i=i: sort(i))
    query.trace_add('write', display)
    display()

    def selected():
        return [tree.set(i, '名称') for i in tree.selection()]

    def copy(_=None):
        if tree.selection():
            tree.clipboard_clear()
            tree.clipboard_append('\n'.join(selected()))
        return 'break'

    def add():
        existing = {r['sig'] for r in app.t_stim.get_data()}
        names = [n for n in selected() if n in app.in_sigs and n not in existing]
        if not names:
            app.log("请选择尚未配置的输入端口")
            return
        app.t_stim.extend([dict(sig=n, typ="rand") for n in names])
        app.tabs.select(2)

    def sample():
        names = selected()
        if len(names) != 1 or names[0] not in app.in_sigs:
            return app.log("请选择一个输入信号")
        expr = names[0]+" === 1'b1"
        prev = app.in_cond.get().strip()
        app.in_cond.set(f"({prev}) && ({expr})" if prev else expr)
        app.tabs.select(1)

    def copy_rows():
        ids = tree.selection() or tree.get_children()
        if ids:
            tree.clipboard_clear()
            tree.clipboard_append('\n'.join('\t'.join(map(str,tree.item(i,'values'))) for i in ids))
    menu = tk.Menu(tree, tearoff=False)
    menu.add_command(label="复制选中行（无选择时复制全部）",command=copy_rows)
    menu.add_command(label="加入激励表",command=add)
    tree.bind("<Button-3>",lambda e:menu.tk_popup(e.x_root,e.y_root))
    tree.bind("<Control-a>",lambda _:tree.selection_set(tree.get_children()))
    tree.bind("<Control-c>", copy)
    app.root.bind("<Control-f>", lambda _: (app.tabs.select(0), search.focus_set()))
    for label, action in [("复制名称",copy), ("加入激励表",add), ("追加采样条件",sample)]:
        ttk.Button(bar, text=label, command=action).pack(side="left", padx=3)
    ttk.Label(bar, text="按列名排序    Ctrl / Shift 多选    用途仅供参考").pack(side="right")
    return tree


def timing(rows):
    """Two adjacent starts at T and T+1, with the same bus assumed."""
    instrs = P.validate_instrs(rows)
    at = {}
    for r in instrs:
        for t in r['lat']:
            at.setdefault(t, set()).add(r['name'])
    warnings = []
    lines = []
    for r in instrs:
        n, beats, out = r['name'], r['beats'], r['lat']
        if min(out) < beats-1:
            warnings.append(f"{n} 输出早于输入收齐")
        if any(len(at[t])>1 for t in out):
            warnings.append(f"{n} 与其他指令同时发出时可能同拍输出")
        prior = sorted({k for t in out for k in at.get(t+1, ())})
        if prior:
            warnings.append(f"{'/'.join(prior)} 后一拍发 {n} 可能同拍输出")
        data = [("I" if t < beats else "·")+("O"*min(2,out.count(t)) if t in out else " ")
                for t in range(16)]
        lines.append(f"{n:16} "+' '.join(data)+"   "+' '.join(map(str,out)))
    header = "指令             "+' '.join(f"{i:<2}" for i in range(16))+"   全部输出延迟"
    return '\n'.join([header]+lines), warnings


def results(app, page):
    bar = ttk.Frame(page)
    bar.pack(fill="x", pady=6)
    seeds = tk.StringVar(value=app.gui.get("seeds","101 102 103 104 105"))
    ttk.Label(bar,text="种子列表  ").pack(side="left")
    ttk.Entry(bar,textvariable=seeds, width=28).pack(side="left")
    seeds.trace_add("write",lambda *_:app.gui.update(seeds=seeds.get()))
    def run():
        app.runner.start(app.out_dir, 'regress', '', '', app.txn_num.get(), app.mode.get(),
                         cases=app._case_tc_names(), seeds=seeds.get().split())

    def rerun():
        if tree.selection():
            row = tree.selection()[0]
            app.run_case.set(tree.set(row,'用例'))
            app.seed.set(tree.set(row,'种子'))
            app.mode.set("debug")
            app.run_make("all")

    for title, action in [("全部回归",run), ("调试选中项",rerun), ("生成报告",lambda:app.run_make("report")),
                          ("停止",lambda:app.runner.cancel())]:
        ttk.Button(bar,text=title,command=action).pack(side="left",padx=4)
    label = ttk.Label(page)
    label.pack(side="bottom",anchor="w",pady=4)
    tree = table(page, {"用例":300,"种子":140,"结果":140,"日志":360})
    tree.tag_configure("pass",foreground=PAL["success"])
    tree.tag_configure("fail",foreground="#C24132")
    def refresh():
        tree.delete(*tree.get_children())
        f = app.out_dir/'sim/log/regress_summary.log'
        if not f.exists():
            label.configure(text="暂无回归记录。回归使用当前磁盘上的用例，请先生成代码。")
            return
        data = f.read_text(encoding='utf8',errors='replace')
        rows = re.findall(r'^\s*(\w+)\s+SEED=(\d+)\s*:\s*(\w+)',data,re.M)
        for case, seed, status in rows:
            tree.insert('', 'end',values=(case,seed,status,f"sim_{case}_{seed}.log"),
                        tags=('pass' if status=='PASS' else 'fail',))
        label.configure(text=f"最近回归    {sum(r[2]=='PASS' for r in rows)} / {len(rows)} 通过     双击查看日志")

    def log(_):
        if tree.selection():
            f = app.out_dir/'sim/log'/tree.set(tree.selection()[0],'日志')
            if f.is_file():
                win = tk.Toplevel(app.root)
                win.title(f.name)
                box = tk.Text(win, bg=PAL['term_bg'],fg=PAL['term_fg'])
                box.pack(fill='both',expand=True)
                with f.open('rb') as stream:
                    stream.seek(max(0,f.stat().st_size-500000))
                    box.insert('end',stream.read().decode('utf8','replace'))
                box.see('end')
                box.configure(state='disabled')
    tree.bind('<Double-1>', log)
    app.result_tree = tree
    refresh()
    return refresh
