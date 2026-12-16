"""Actions on selected rows and optional stimulus value helpers."""
import re
import tkinter as tk
from tkinter import ttk, messagebox
from . import patcher as P


def bits(port,params):
    dims = re.findall(r'\[([^]]+)\]',port['text'])
    width=1
    def bound(expr):
        m=re.fullmatch(r'(\w+)(?:([+-])(\d+))?',expr.replace(' ',''))
        if not m:
            raise ValueError
        return int(params.get(m[1],m[1]))+int((m[2] or '')+(m[3] or '0'))
    try:
        for d in dims:
            a,b=d.split(':')
            width*=abs(bound(a)-bound(b))+1
        return width if width<=4096 else None
    except ValueError:
        return None


def constrain(a):
    rows = a.t_stim.selected()
    if not rows:
        return a.log("请先选择一行或多行激励")
    win = tk.Toplevel(a.root)
    win.title("约束助手")
    win.transient(a.root)
    win.grab_set()
    box = ttk.Frame(win,padding=16)
    box.pack(fill="both",expand=True)
    sigs=[r.vars['sig'].get() for r in rows]
    widths={a.widths.get(n) for n in sigs}
    width=next(iter(widths)) if len(widths)==1 else None
    ttk.Label(box,text=f"选中 {len(rows)} 行   /   {width or '混合或未知'} bit",style="Badge.TLabel").pack(anchor='w')
    typ=tk.StringVar(value=rows[0].vars['typ'].get() or 'fixed')
    val=tk.StringVar(value=rows[0].vars['val'].get())
    ttk.Combobox(box,textvariable=typ,values=P.RANDOM_TYPES,state='readonly').pack(fill='x',pady=6)
    field=ttk.Entry(box,textvariable=val,width=44,font='TkFixedFont')
    field.pack(fill='x')
    bar=ttk.Frame(box)
    bar.pack(fill='x',pady=6)
    def preset(k,s):
        typ.set(k)
        val.set(s)
    choices=[("全零","fixed","'0"),("全一","fixed","'1"),("有效率 90%","dist","0:10, 1:90")]
    if width:
        choices += [("边界","inside",f"0, 1, {2**width-1}"),("交替","fixed",f"{width}'b"+('10'*width)[:width])]
    for title,k,s in choices:
        ttk.Button(bar,text=title,width=0,command=lambda k=k,s=s:preset(k,s)).pack(side="left",padx=2)
    view=ttk.Label(box,wraplength=420,justify="left")
    view.pack(fill='x',pady=8)
    pair=ttk.Frame(box)
    left,right=ttk.Entry(pair,width=10),ttk.Entry(pair,width=10)
    pair_label=ttk.Label(pair)
    left.pack(side="left")
    pair_label.pack(side="left",padx=5)
    right.pack(side="left")
    def append():
        x,y=left.get().strip(),right.get().strip()
        if not x:
            return
        if typ.get()=="dist" and not y:
            return
        item=(f"[{x}:{y}]" if y else x) if typ.get()=="inside" else f"{x}:{y}"
        val.set(", ".join(filter(None,[val.get().strip().strip("()"),item])))
        left.delete(0,'end')
        right.delete(0,'end')
    ttk.Button(pair,text="追加一项",command=append).pack(side='right')
    def preview(*_):
        k,s=typ.get(),val.get().strip()
        if k in ("dist","inside"):
            pair.pack(fill="x",before=view,pady=4)
            pair_label.configure(text="至" if k=="inside" else "权重")
        else:
            pair.pack_forget()
        field.configure(state="disabled" if k=="rand" else "normal")
        try:
            shown="'h"+s[2:] if k=="fixed" and re.fullmatch(r"0x[\da-fA-F]+",s) else s
            lines=P.gen_stim_constraints([dict(sig=sigs[0],typ=k,val=shown)],set(a.in_sigs))
            if k=='fixed' and re.fullmatch(r"\d+|0x[\da-fA-F]+",s):
                v=int(s,16 if s.startswith('0x') else 10)
                lines.append(f"DEC  {v}     HEX  {v:X}     BIN  {v:b}")
            if k=="dist":
                pairs=[p.split(':') for p in s.strip("()").split(',')]
                if all(len(x)==2 and all(t.strip().isdigit() for t in x) for x in pairs):
                    total=sum(int(w) for _,w in pairs)
                    if total:
                        lines.extend(f"{x}    {int(w)/total:.1%}" for x,w in pairs)
            view.configure(text='\n'.join(lines))
        except (P.PatchError,ValueError) as ex:
            view.configure(text=str(ex))
    def apply():
        k,s=typ.get(),val.get().strip()
        if k=='rand':
            s=''
        if k=='fixed' and re.fullmatch(r'0x[\da-fA-F]+',s):
            s="'h"+s[2:]
        try:
            P.gen_stim_constraints([dict(sig=n,typ=k,val=s) for n in sigs],set(a.in_sigs))
        except P.PatchError as ex:
            return messagebox.showerror('约束有误',str(ex),parent=win)
        for r in rows:
            r.vars["typ"].set(k)
            r.vars["val"].set(s)
        win.destroy()
    for v in (typ,val):
        v.trace_add('write',preview)
    preview()
    ttk.Button(box,text="应用到选中行",command=apply,style="Primary.TButton").pack(fill="x")


def actions(a):
    stim,cases=a.t_stim,a.t_case
    stim.actions.append(("批量设置约束",lambda:constrain(a)))
    ttk.Button(stim.top,text="约束助手",command=lambda:constrain(a)).pack(side="left")
    def detail(grid,title,describe):
        frame=ttk.Frame(a.pages[1 if grid is stim else 2].inner,style="Card.TFrame",padding=10)
        frame.pack(fill="x",pady=5)
        ttk.Label(frame,text=title,style="CardTitle.TLabel").pack(anchor="w")
        text=ttk.Label(frame,style="Card.TLabel",font="TkFixedFont",padding=(0,6),wraplength=780)
        text.pack(fill="x")
        def update(*_):
            selected=grid.selected() or grid.rows
            if not selected:
                text.configure(text="点击新增，或从端口页选择信号。")
                return
            try:
                text.configure(text=describe(selected[0]))
            except (P.PatchError,ValueError) as ex:
                text.configure(text=str(ex))
        grid.tree.bind("<<TreeviewSelect>>",update)
        grid.bind("<<RowsChanged>>",update,add="+")
        grid.bind("<Map>",update)
        return update
    def stimulus(r):
        d={k:v.get() for k,v in r.vars.items()}
        return f"{d['sig']}    {a.widths.get(d['sig']) or '?'} bit\n\n"+"\n".join(P.gen_stim_constraints([d],set(a.in_sigs)))
    def model(r):
        kind = r.vars['kind'].get()
        code = P._mask_sv_comments(r.extra.get("rm_code") or "")
        from .workbench import check_fields
        checks = check_fields(code)
        meta = r.extra.get("meta") or {}
        sources = meta.get("custom_sources", {})
        overrides = []
        for item in r.extra.get("custom", []):
            sig = item["sig"]
            owner = sources.get(sig, {}).get("class")
            label = f"{owner}." if owner and owner != meta.get("class_name") else ""
            overrides.append(f"{label}{sig} = {item['val']}")
        overrides = ", ".join(overrides)
        source = ""
        if meta.get("rm_def_class"):
            source = f"    {meta['rm_def_class']}::{meta['rm_fn']}"
        if meta.get("complex_custom"):
            overrides += "  （含复杂逻辑，请核对源码）"
        return (f"{r.vars['name'].get()}    /    {kind}    /    {a.model_label(kind, meta)}{source}\n"
                f"用例覆盖    {overrides or '无'}\n"
                f"直接启用    {', '.join(sorted(checks)) or '未识别'}\n"
                f"待核对      {', '.join(n for n in a.popups.outputs if n not in checks) or '无'}")
    a.stim_detail=detail(stim,"约束预览",stimulus)
    a.case_detail=detail(cases,"用例详情    /    单击表格中的自定义信号或 RM 状态进行编辑",model)
    def case(action):
        rows=cases.selected()
        if not rows:
            return a.log("请先选择用例")
        names=[]
        for row in rows:
            meta=row.extra.get('meta') or {}
            try:
                names.append(meta.get("reg_name") or P.case_names(row.vars["name"].get())[1])
            except P.PatchError as ex:
                return a.log(str(ex))
        a.run_case.set(names[0])
        if action=='source':
            rel=(rows[0].extra.get("meta") or {}).get("source_file") or f"tb/tests/{names[0]}.sv"
            a.popups.edit_file(a.out_dir,rel,a.log)
        elif action=='regress':
            a.tabs.select(4)
            a.regress(names)
        else:
            a.run_make(action)
    for title,act in [("运行用例","all"),("打开源文件","source"),("查看波形","gui"),("回归选中用例","regress")]:
        cases.actions.append((title,lambda k=act:case(k)))
        if act in ("all","regress"):
            ttk.Button(cases.top,text=title,width=0,command=lambda k=act:case(k)).pack(side="left",padx=2)
