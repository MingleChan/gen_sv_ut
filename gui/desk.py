"""Navigation and project summary for the Tk workbench."""
import shutil
import tkinter as tk
from pathlib import Path
from tkinter import ttk, font, messagebox
from . import workbench as W
from .widgets import OutputPanels, ScrollableFrame, ToolTip
from .theme import PAL


def button(parent,label,fn,style="TButton",side="left"):
    w = ttk.Button(parent,text=label,width=0,command=fn,style=style)
    w.pack(side=side,padx=3)
    return w


def build(a):
    r = a.root
    style = ttk.Style(r)
    style.layout('Pages.TNotebook.Tab',[])
    style.configure("Pages.TNotebook",tabmargins=0,borderwidth=0)
    head = ttk.Frame(a.view,padding=(9,8),style='Card.TFrame')
    head.pack(fill='x')
    body = ttk.Frame(a.view)
    body.pack(fill='both',expand=True)
    rail = ttk.Frame(body,padding=(7,10))
    rail.pack(side='left',fill='y')
    a.v_pane = ttk.PanedWindow(body,orient='vertical')
    a.v_pane.pack(fill='both',expand=True,padx=6,pady=5)
    tabs = a.tabs = ttk.Notebook(a.v_pane,style="Pages.TNotebook")
    pages = [ttk.Frame(tabs,padding=5) for i in range(7)]
    labels = ["DUT 端口","指令时序","随机激励","测试用例","回归管理","工程概览","问题定位"]
    for page,name in zip(pages,labels):
        tabs.add(page,text=name)
    def toggle(_=None):
        if rail.winfo_manager():
            rail.pack_forget()
        else:
            rail.pack(side="left",fill="y",before=a.v_pane)
        a.gui["rail"] = bool(rail.winfo_manager())
    from .launcher import project_menu
    project_menu(head, a, toggle)
    title = ttk.Label(head,text=a.dut["module"],style="CardTitle.TLabel",width=13)
    title.pack(side="left",padx=6)
    ToolTip(title,str(a.out_dir))
    a.btn_run = button(head,"编译运行",lambda:a.run_make("all"),"Primary.TButton","right")
    button(head,"生成代码",a.on_generate,side="right")
    button(head,"预览差异",a.preview,side="right")
    button(head,"撤销",a.undo,side="right")
    button(head,"重做",lambda:a.undo(True),side="right")
    a.state = ttk.Label(head,style="CardMuted.TLabel",width=1)
    a.state.pack(side="left",fill="x",expand=True)
    a.nav={}
    for i in [5,0,1,2,3,4,6]:
        b = ttk.Button(rail,text=labels[i],width=14,command=lambda n=i:tabs.select(n))
        b.pack(fill='x',pady=2)
        a.nav[i]=b
    ttk.Separator(rail).pack(fill='x',pady=10)
    for label,rel in [("RTL 文件列表","rtl/rtl.f"),("Makefile","sim/Makefile"),("默认 RM","tb/env/dut_rm.sv")]:
        ttk.Button(rail,text=label,style='Nav.TButton',command=lambda f=rel:a.popups.edit_file(a.out_dir,f,a.log)).pack(fill='x')
    ttk.Button(rail,text="切换主题",command=lambda:theme(a,not a.gui.get("dark"))).pack(side='bottom',fill='x')
    a.window_actions["<Control-b>"] = toggle
    a.window_actions["<Control-j>"] = lambda _:a.toggle_output()
    if not a.gui.get("rail",True):
        toggle()
    def zoom(e):
        change = 1 if e.delta>0 else -1
        adjust_fonts(a,change)
        return 'break'
    a.window_actions["<Control-MouseWheel>"] = zoom
    def compact(event):
        if event.widget is not r or getattr(a,"last_width",None)==event.width:
            return
        a.last_width=event.width
        if event.width<1100 and rail.winfo_manager() and a.gui.get('rail',True):
            rail.pack_forget()
        elif event.width>=1100 and not rail.winfo_manager() and a.gui.get('rail',True):
            rail.pack(side="left",fill="y",before=a.v_pane)
    a.window_actions["<Configure>"] = compact
    a.in_cond = tk.StringVar()
    a.mode = tk.StringVar()
    a.run_case,a.seed,a.txn_num = tk.StringVar(),tk.StringVar(),tk.StringVar()
    a.port_tree = W.ports(a,pages[0])
    cond = ttk.Frame(pages[1])
    cond.pack(fill="x",pady=(0,8))
    ttk.Label(cond,text="输入采样条件").pack(side="left",padx=5)
    button(cond,"点选信号",lambda:a.conditions.open(),side="right")
    ttk.Entry(cond,textvariable=a.in_cond,font="TkFixedFont").pack(fill="x",expand=True)
    a.pages = []
    tables = []
    for page, height in zip(pages[1:4], (210, 130, 155)):
        split = tk.PanedWindow(page, orient="vertical", bd=0, sashwidth=6, relief="flat")
        split.pack(fill="both", expand=True)
        table = ttk.Frame(split)
        detail = ScrollableFrame(split)
        split.add(table, minsize=180, stretch="always")
        split.add(detail, minsize=55, height=height, stretch="never")
        tables.append(table)
        a.pages.append(detail)
    a._build_tables(*tables)
    a.timeline = W.Wave(a.pages[0].inner)
    a.timeline.pack(fill="x",pady=6)
    from .conditions import ConditionEditor, merge_instructions
    a.conditions = ConditionEditor(a)
    button(a.t_instr.top, "合并到输入采样条件", lambda: merge_instructions(a))
    a.t_instr.actions.append(("合并到输入采样条件", lambda: merge_instructions(a)))
    from .helpers import actions
    actions(a)
    a.refresh_results = W.results(a,pages[4])
    overview = pages[5]
    a.heading = ttk.Label(overview,style="CardTitle.TLabel",padding=10,width=1)
    a.heading.pack(fill="x",pady=(0,6))
    tools = ttk.Frame(overview)
    tools.pack(side="bottom",fill="x",pady=5)
    button(tools,"重新检查",a.check)
    button(tools,"复制工程路径",lambda:copy(r,str(a.out_dir)))
    button(tools,"复制生成命令",lambda:copy(r,'python gen_sv_ut.py -f "'+a.dut['dut_file']+'" -m '+a.dut["module"]))
    button(tools,"搜索源文件",lambda:a.popups.search_project(a.out_dir))
    a.window_actions["<Control-Shift-F>"] = lambda _:a.popups.search_project(a.out_dir)
    summary = W.table(overview,{"检查项":164,"当前配置":440,"操作":150})
    summary.bind("<Double-1>",lambda _:tabs.select(a.jump[summary.focus()]) if summary.focus() else None)
    a.bottom = ttk.Frame(a.v_pane)
    statusbar = ttk.Frame(a.bottom)
    statusbar.pack(fill="x")
    def show_output(view):
        if not a.outputs.winfo_manager():
            a.toggle_output()
        a.outputs.select_view(view)
    for view in ("终端","操作","双栏"):
        button(statusbar,view,lambda v=view:show_output(v),"Link.TButton","right")
    a.sync_button = button(statusbar,"同步代码",lambda:a.live.request(),"Link.TButton","right")
    a.status = ttk.Label(statusbar,width=1,padding=4,cursor="hand2")
    a.status.pack(fill="x",expand=True,side="left")
    a.status.bind("<Button-1>",lambda _:messagebox.showinfo("配置提示","\n".join(a.diagnostics),parent=r) if a.diagnostics else None)
    bar = ttk.Frame(a.bottom,style="Card.TFrame",padding=4)
    bar.pack(fill="x",pady=(0,4))
    for label,fn in [("日志",a.toggle_output),("停止",lambda:a.cancel()),("波形",lambda:a.run_make('gui')),
                     ("仿真",lambda:a.run_make("sim")),("编译",lambda:a.run_make("comp"))]:
        button(bar,label,fn,side="right")
    for label,var,width in [("Seed",a.seed,7),("笔数",a.txn_num,6)]:
        ttk.Entry(bar,textvariable=var,width=width).pack(side="right",padx=3)
        ttk.Label(bar,text=label,style="CardMuted.TLabel").pack(side="right",padx=2)
    ttk.Combobox(bar,textvariable=a.mode,state="readonly",width=9,values=("debug","normal","fast","coverage")).pack(side="right",padx=4)
    ttk.Label(bar,text="用例",style="CardMuted.TLabel").pack(side="left",padx=4)
    a.cb_run = ttk.Combobox(bar,textvariable=a.run_case,state="readonly",width=6,postcommand=a._refresh_run_cases)
    a.cb_run.pack(fill="x",expand=True)
    a.outputs = OutputPanels(a.bottom)
    a.outputs.pack(fill="both",expand=True)
    for t in (a.outputs.run_text,a.outputs.log_text):
        t.configure(height=3)
    a.v_pane.add(tabs,weight=1)
    a.v_pane.add(a.bottom,weight=0)

    def initial_split(event):
        if event.height > 1:
            a.v_pane.unbind("<Configure>", binding)
            a.v_pane.after_idle(a.fit_output)
    binding = a.v_pane.bind("<Configure>", initial_split, add="+")
    from .diagnostics import Diagnostics
    a.issues = Diagnostics(a,pages[6])
    def select(*_):
        current = tabs.index("current")
        for i,b in a.nav.items():
            b.configure(style='Active.TButton' if i==current else 'Nav.TButton')
        if current==0:
            a.refresh_ports()
        if current==5 and hasattr(a,'tables'):
            a.check()
    tabs.bind("<<NotebookTabChanged>>",select)
    tabs.select(5)
    def update(state, cases_changed):
        cond,ins,stim,cases = state
        if cases_changed:
            a.checked = set()
            for case in cases:
                a.checked.update(W.rm_checks(case.get("rm_code") or "")[1])
        checked = a.checked
        a.state.configure(text="有未保存修改" if state!=a.saved else a.run_state)
        a.heading.configure(text=f"{a.dut['module']}     /     {a.out_dir}")
        sizes=[len(a.dut['ports']),len(ins),len(stim),len(cases)]
        for i,num in enumerate(sizes):
            a.nav[i].configure(text=f"{labels[i]}    {num}")
        if tabs.index("current") != 5:
            return
        summary.delete(*summary.get_children())
        a.jump={}
        rtl = Path(a.dut['dut_file'])
        listing = a.out_dir/"rtl/rtl.f"
        if not listing.is_file():
            line="缺少 rtl.f"
        elif not rtl.is_file():
            line="路径不可用"
        elif rtl.stat().st_mtime>listing.stat().st_mtime:
            line="源文件较新，请核对接口"
        else:
            line=rtl.name
        missing = [x for x in ['uvs','uvd','make'] if not shutil.which(x)]
        items = [('设计源文件',line,0),('时钟 / 复位',f"{a.dut['clk_name']}   /   {a.dut['rst_name']}",0),
                 ('输入采样',cond or '默认采样条件',1),('指令时序',', '.join(x['name'] for x in ins) or "默认指令",1),
                 ('输入约束',f"{len(stim)} 项配置，{len(a.in_sigs)} 个可激励输入",2),
                 ('黄金模型',f"{sum(bool(c.get('rm_code')) for c in cases)} / {len(cases)} 已编辑    ·    {len(checked.intersection(a.popups.outputs))} 个输出含直接检查赋值",3),
                 ('工具环境',"未找到 "+"、".join(missing) if missing else "工具可用",4)]
        for i,(name,value,idx) in enumerate(items):
            key=summary.insert('','end',values=(name,value,labels[idx]),tags=('odd' if i%2 else 'even',))
            a.jump[key]=idx
    a.update_overview = update
    a.run_state = "已加载工程"


def copy(root,s):
    root.clipboard_clear()
    root.clipboard_append(s)


LIGHT = PAL.copy()
def theme(a,dark):
    a.gui["dark"]=dark
    PAL.update(LIGHT)
    if dark:
        PAL.update(bg="#181D27",card="#222A38",card_alt="#1F2633",head="#283245",zebra="#273142",new_row="#175848",
                   border="#39465A",fg="#E0E8F6",title="#F1F5FF",muted="#A6B5CB",primary="#3169C9",success="#087C70")
    st=ttk.Style(a.root)
    from .table_controls import control_styles
    control_styles(st, dark)
    for prefix,bg in [("",'bg'),('Card','card'),('Head','head'),('Action','card_alt')]:
        for widget in ['TFrame','TLabel']:
            st.configure((prefix+'.' if prefix else '')+widget,background=PAL[bg],foreground=PAL['fg'])
    for label in ("CardMuted","CardTitle","ColHead","HeadTitle","Badge","Tip"):
        st.configure(label+".TLabel",background=PAL['card'] if label.startswith('Card') else PAL['head'],
                     foreground=PAL['muted' if label=='CardMuted' else 'title'])
    st.configure("TRadiobutton", background=PAL["card"], foreground=PAL["fg"],
                 indicatorbackground=PAL["card"], indicatorforeground=PAL["primary"])
    st.map("TRadiobutton", background=[("active", PAL["card_alt"])])
    for kind in ('TNotebook','TPanedwindow','TCheckbutton','TButton','Treeview.Heading','Treeview','TCombobox','TSpinbox','TEntry'):
        bg = PAL['head' if kind=='Treeview.Heading' else 'card']
        st.configure(kind,background=bg,fieldbackground=bg,foreground=PAL['fg'],bordercolor=PAL['border'],
                     lightcolor=bg,darkcolor=bg,arrowcolor=PAL['muted'],insertcolor=PAL['fg'])
    for kind in ("TEntry", "TCombobox"):
        st.configure("New."+kind, fieldbackground=PAL["new_row"])
        st.map("New."+kind, fieldbackground=[("readonly",PAL["new_row"])])
    st.configure("Project.TMenubutton", padding=(10, 5), background=PAL["head"], foreground=PAL["fg"],
                 arrowcolor=PAL["fg"], bordercolor=PAL["border"], lightcolor=PAL["head"], darkcolor=PAL["head"])
    st.map("Project.TMenubutton", background=[("active", PAL["primary"])],
           foreground=[("active", "white")], arrowcolor=[("active", "white")])
    st.map("TButton",background=[("active",PAL["head"])])
    for kind in ['TCombobox','TEntry']:
        st.map(kind,fieldbackground=[('readonly',PAL['card_alt'])])
    for kind,active in [('Active',True),('Nav',False)]:
        bg=PAL['primary'] if active else PAL['bg']
        st.configure(kind+'.TButton',padding=(9,8),anchor="w",background=bg,foreground='white' if active else PAL['fg'],
                     lightcolor=bg,darkcolor=bg,bordercolor=bg,relief="flat")
        st.map(kind+'.TButton',background=[('active',PAL['primary'] if active else PAL['head'])])
    a.root.configure(bg=PAL['bg'])
    def paint(w):
        if isinstance(w,tk.Frame):
            w.configure(bg=PAL['card'],highlightbackground=PAL['border'])
        elif isinstance(w, tk.PanedWindow) and not isinstance(w, ttk.Panedwindow):
            w.configure(bg=PAL["border"])
        elif isinstance(w,ttk.Treeview):
            w.tag_configure('configured', foreground="#93C5FD" if dark else PAL["primary"])
            w.tag_configure('odd',background=PAL['zebra'])
            w.tag_configure('new',background=PAL['new_row'])
        for child in w.winfo_children():
            paint(child)
    paint(a.root)
    for area in a.pages:
        area.master.configure(bg=PAL['border'])
        area.canvas.configure(bg=PAL['bg'])
    a.outputs.log_text.configure(bg=PAL['card'],fg=PAL['fg'])
    st.configure("Horizontal.TProgressbar",background=PAL["primary"],troughcolor=PAL["head"],thickness=6,bordercolor=PAL["border"])
    st.configure("Link.TButton",background=PAL['head'],foreground=PAL['muted'])
    st.configure("Head.TCheckbutton",background=PAL['head'],foreground=PAL['muted'])
    a.outputs.log_text.tag_configure("ok",foreground="#46D9AA" if dark else "#15803D")
    a.outputs.log_text.tag_configure("cmd",foreground="#8AB9FF" if dark else "#1D4ED8")
    a.timeline.draw()
    if hasattr(a,'tables'):
        a.check()


def adjust_fonts(a,delta):
    for f in a.root._cjk_fonts.values():
        f.configure(size=max(7,min(16,f.cget("size")+delta)))
    for name in ["TkDefaultFont","TkFixedFont"]:
        f=font.nametofont(name)
        f.configure(size=max(8,min(18,f.cget('size')+delta)))
    ttk.Style(a.root).configure("Treeview",rowheight=font.nametofont("TkDefaultFont").metrics("linespace")+10)
