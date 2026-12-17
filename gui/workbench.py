"""Views backed by the live editor rows. No separate project settings."""
import re
import webbrowser
import fnmatch
from functools import lru_cache
from .helpers import bits
import tkinter as tk
from tkinter import ttk, messagebox

from . import patcher as P
from .theme import PAL
from .widgets import ActionMenu, ToolTip
from .timing import Wave, timing, completion_notes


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


def check_fields(text):
    return set(re.findall(r"\bcheck_(\w+)\s*=(?!=)\s*(?:1'b1|1|'1)\s*;",text))


@lru_cache(maxsize=256)
def rm_checks(raw):
    code = P._mask_sv_comments(raw)
    return bool(re.search(r"\bcheck_\w+\s*=", code)), frozenset(check_fields(code))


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
    params = {p['name']:app._param_val(p) for p in d['params']}
    app.widths = {p['name']:bits(p,params) for p in d['ports']}
    filt=tk.StringVar(value="全部")
    ttk.Combobox(head,textvariable=filt,values=["全部","input","output","inout","未配置","未检查"],width=7,state="readonly").pack(side="left",padx=5)
    tree = table(page, {"名称":165, "方向":80, "位宽":75, "维度 / 参数值":132, "用途建议":103, "状态":100,"声明":260})
    rows = [(n,'参数','',v,'','',p['text']) for p in d['params'] for n,v in [(p['name'],params[p['name']])]]
    data=set(app.all_sigs)
    inputs=set(app.in_sigs)
    rows += [(n,p['direction'],app.widths[n] or "?",app._port_width(p),
              role(n) if n in data else '时钟 / 复位','',p['text']) for p in d['ports'] for n in [p['name']]]
    tree.tag_configure("input",foreground="#287DC1")
    tree.tag_configure("output",foreground="#0D9488")
    app.checked=set()
    # Keep tree items and change their visibility instead of rebuilding all rows on search.
    cached={}
    search_text = {row[0]: " ".join(map(str, row)).lower() for row in rows}
    def display(*_):
        needle=query.get().strip().lower()
        category=filt.get()
        try:
            pattern=re.compile(needle[1:],re.I) if needle.startswith('/') else None
        except re.error:
            return
        config={r.vars['sig'].get():r.vars['typ'].get() for r in app.t_stim.rows} if hasattr(app,'t_stim') else {}
        chosen=set(selected()) if tree.selection() else set()
        visible=[]
        for row in rows:
            n,dr=row[:2]
            status=config.get(n,"未配置") if n in inputs else ("有检查" if n in app.checked else "未检查") if dr in ("output","inout") else "—"
            if category not in ("全部",dr,status):
                continue
            if needle and not (pattern.search(search_text[n]) if pattern else
                 fnmatch.fnmatchcase(n.lower(),needle) if "*" in needle or "?" in needle else needle in search_text[n]):
                continue
            values=(*row[:5],status,row[6])
            if n not in cached:
                cached[n]=(tree.insert("", "end",values=values,tags=(dr,)),values)
            iid,old=cached[n]
            if values!=old:
                tree.item(iid,values=values)
                cached[n]=(iid,values)
            visible.append(iid)
        tree.set_children("",*visible)
        if chosen:
            shown=set(visible)
            tree.selection_set([cached[n][0] for n in chosen if cached[n][0] in shown])
    app.refresh_ports=display
    def debounce(*_):
        if getattr(tree,"timer",None):
            tree.after_cancel(tree.timer)
        tree.timer=tree.after(120,display)
    def search_now(text):
        query.set(text)
        tree.after_cancel(tree.timer)
        tree.timer=None
        display()
    def cancel_search(_):
        if getattr(tree, "timer", None):
            tree.after_cancel(tree.timer)
    tree.bind("<Destroy>", cancel_search, add="+")
    app.search_ports=search_now
    filt.trace_add("write",display)
    def sort(col, reverse=False):
        rows.sort(key=lambda r: str(r[col]).lower(), reverse=reverse)
        tree.heading(col, command=lambda: sort(col, not reverse))
        display()

    for i, key in enumerate(tree['columns']):
        tree.heading(key, command=lambda i=i: sort(i))
    query.trace_add('write', debounce)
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
        names = [n for n in selected() if n in inputs and n not in existing]
        if not names:
            app.log("请选择尚未配置的输入端口")
            return
        app.t_stim.extend([dict(sig=n, typ="rand") for n in names], highlight=True)
        app.tabs.select(2)

    def sample():
        from .conditions import SamplingDialog
        names = selected()
        if not names or not inputs.issuperset(names):
            return app.log("请选择一个或多个输入信号，不含时钟和复位")
        return SamplingDialog(app, names=names)

    def copy_rows():
        ids = tree.selection() or tree.get_children()
        if ids:
            tree.clipboard_clear()
            tree.clipboard_append('\n'.join('\t'.join(map(str,tree.item(i,'values'))) for i in ids))
    def context(e):
        key=tree.identify_row(e.y)
        if not key:
            return
        if key not in tree.selection():
            tree.selection_set(key)
        n=tree.set(key,'名称')
        from .desk import copy as put
        expr=("in_txn." if n in inputs else "exp_txn.")+n
        items = [("复制信号名", "Ctrl+C", copy), ("复制选中行", "", copy_rows),
                 ("复制声明", "", lambda: put(tree, tree.set(key, "声明"))),
                 ("复制事务字段", expr.split(".")[0], lambda: put(tree, expr))]
        if tree.set(key,'方向') in ('output','inout'):
            items.append(("复制检查赋值", "check_", lambda: put(tree, f"exp_txn.check_{n} = 1'b1;")))
        items.extend([("加入激励表", "", add), ("设置采样条件", "", sample),
                      ("搜索信号引用", "", lambda: app.popups.search_project(app.out_dir,n)),
                      ("定位 RTL 声明", "", lambda: app.popups.show_source(d['dut_file'],needle=n))])
        ActionMenu(tree, e.x_root, e.y_root, "端口操作", items)
    tree.bind("<Button-3>",context)
    tree.bind("<Control-a>",lambda _:tree.selection_set(tree.get_children()))
    tree.bind("<Control-c>", copy)
    app.window_actions["<Control-f>"] = lambda _: (app.tabs.select(0), search.focus_set())
    for label, action in [("复制名称",copy), ("加入激励表",add), ("设置采样条件",sample)]:
        ttk.Button(bar, text=label, command=action).pack(side="left", padx=3)
    ttk.Label(bar, text="按列名排序    Ctrl / Shift 多选    用途仅供参考").pack(side="right")
    return tree


def results(app, page):
    bar = ttk.Frame(page)
    bar.pack(fill="x", pady=6)
    seeds = tk.StringVar(value=app.gui.get("seeds","101 102 103 104 105"))
    ttk.Label(bar,text="种子列表  ").pack(side="left")
    entry=ttk.Entry(bar,textvariable=seeds,width=18)
    entry.pack(side="left")
    def more():
        from tkinter import simpledialog
        first=simpledialog.askinteger("连续种子","起始种子",parent=page,minvalue=0,initialvalue=101)
        if first is None:
            return
        count=simpledialog.askinteger("连续种子","数量",parent=page,minvalue=1,maxvalue=1000,initialvalue=10)
        if count:
            seeds.set(" ".join(map(str,range(first,first+count))))
    ttk.Button(bar,text="连续",width=0,command=more).pack(side="left")
    jobs = tk.StringVar(value=str(app.gui.get("regress_jobs", 1)))
    ttk.Label(bar, text="并行数").pack(side="left", padx=(8, 3))
    spin = ttk.Spinbox(bar, from_=1, to=64, textvariable=jobs, width=3)
    spin.pack(side="left")
    ToolTip(spin, "同时运行的仿真任务数（1 到 64），请考虑 CPU、内存及 UVS 许可数量")
    seeds.trace_add("write",lambda *_:app.gui.update(seeds=seeds.get()))
    rows=[]
    filter_by=tk.StringVar(value="全部")
    app.retries=[]
    def run(names=None):
        if app.runner.proc is not None:
            return app.log("请等待当前任务结束")
        if not re.fullmatch(r"[0-9]+(?:\s+[0-9]+)*",seeds.get().strip()):
            return messagebox.showwarning("回归种子","请输入空格分隔的整数",parent=page)
        if not re.fullmatch(r"[1-9][0-9]?", jobs.get()) or int(jobs.get()) > 64:
            return messagebox.showwarning("并行数", "请输入 1 到 64 的整数", parent=page)
        workers = int(jobs.get())
        if workers > 1:
            path = app.out_dir / "sim" / "Makefile"
            if not path.is_file() or "REGRESS_JOBS" not in path.read_text(errors="replace"):
                return messagebox.showwarning("并行回归", "请先更新工程的 Makefile 和 uvs_tools.py", parent=page)
        app.gui["regress_jobs"] = workers
        if not app.prepare():
            return
        available = app._case_tc_names()
        chosen = list(dict.fromkeys(names or available))
        if not chosen or not set(chosen).issubset(available):
            return app.log("没有可运行的用例，或选中的用例已失效")
        counts=list(dict.fromkeys(seeds.get().split()))
        app.reg_total=len(chosen)*len(counts)
        app.reg_count=0
        app.progress.configure(value=0, maximum=max(1, app.reg_total))
        app.runner.start(app.out_dir,'regress','','',app.txn_num.get(),app.mode.get(),
                         cases=chosen,seeds=counts,jobs=workers)

    app.regress=run

    def rerun():
        if tree.selection():
            row = tree.selection()[0]
            if tree.set(row, '用例') not in app._case_tc_names():
                return app.log("该历史用例已失效")
            app.run_case.set(tree.set(row,'用例'))
            app.seed.set(tree.set(row,'种子'))
            app.mode.set("debug")
            app.run_make("all")

    def retry():
        if app.runner.proc:
            return
        failed=[(tc,seed) for tc,seed,result in rows if result!="PASS"]
        if not failed:
            return app.log("没有失败记录")
        if app.prepare():
            app.retries=failed
            app.next_retry()

    def report():
        path = app.out_dir/'sim/log/report.html'
        if path.is_file():
            webbrowser.open(path.as_uri())
        else:
            app.log("请先生成报告")

    ttk.Button(bar, text="全部回归", command=run, style="Primary.TButton", width=0).pack(side="left", padx=6)
    ttk.Button(bar, text="停止", command=app.cancel, width=0).pack(side="left")
    actions = ttk.Frame(page)
    actions.pack(fill="x", pady=(0, 4))
    for title, action in [("调试选中项",rerun),("重跑失败项",retry)]:
        ttk.Button(actions,text=title,command=action,width=0).pack(side="left",padx=3)
    footer=ttk.Frame(page)
    footer.pack(side='bottom',fill='x',pady=4)
    for title,fn in [("生成报告",lambda:app.run_make("report")),("打开报告",report)]:
        ttk.Button(actions,text=title,command=fn,width=0).pack(side="right",padx=2)
    ttk.Combobox(footer,textvariable=filter_by,width=11,state='readonly',
                 values=["全部","仅失败","PASS","FAIL","TIMEOUT","ERROR","UNCHECKED"]).pack(side="left")
    label = ttk.Label(footer,width=1)
    label.pack(side="left",fill='x',expand=True,padx=6)
    app.progress=ttk.Progressbar(page)
    app.progress.pack(fill='x',pady=(0,5))
    tree = table(page, {"用例":220,"种子":95,"结果":130,"上次":120,"日志":320})
    tree.tag_configure("pass",foreground="#109B81")
    tree.tag_configure("fail",foreground="#DC5239")
    def display(*_):
        tree.delete(*tree.get_children())
        previous=app.gui.get('previous_regression',{})
        category = filter_by.get()
        for case,seed,status in rows:
            if category not in ("全部",status) and not (category=="仅失败" and status!="PASS"):
                continue
            tree.insert('', 'end',values=(case,seed,status,previous.get(case+'/'+seed,"—"),f"sim_{case}_{seed}.log"),
                        tags=('pass' if status=='PASS' else 'fail',))
    filter_by.trace_add("write",display)
    def refresh():
        f=app.out_dir/'sim/log/regress_summary.log'
        data=f.read_text(encoding='utf8',errors='replace') if f.is_file() else ""
        rows[:]=re.findall(r'^\s*(\w+)\s+SEED=(\d+)\s*:\s*(\w+)',data,re.M)
        snapshot={tc+'/'+sd:status for tc,sd,status in rows}
        stamp=f.stat().st_mtime_ns if f.is_file() else None
        if rows and app.gui.get("summary_stamp")!=stamp:
            app.gui["previous_regression"]=app.gui.get("last_regression",{})
            app.gui["last_regression"]=snapshot
            app.gui["summary_stamp"]=stamp
        app.result_by_case = {}
        for key, status in app.gui.get("last_regression", {}).items():
            tc = key.partition("/")[0]
            if app.result_by_case.get(tc, "PASS") == "PASS":
                app.result_by_case[tc] = status
        display()
        passed=sum(r[2]=='PASS' for r in rows)
        label.configure(text=f"最近回归    {passed} / {len(rows)} 通过     双击查看日志" if rows else "暂无回归记录")
        if not getattr(app,'reg_total',0):
            app.progress.configure(maximum=max(1,len(rows)),value=len(rows))
    app.reg_total=0
    def log(_):
        if tree.selection():
            f = app.out_dir/'sim/log'/tree.set(tree.selection()[0],'日志')
            if f.is_file():
                app.issues.load_log(f)
    tree.bind('<Double-1>', log)
    app.result_tree = tree
    refresh()
    return refresh
