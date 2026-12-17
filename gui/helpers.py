"""Actions on selected rows and optional stimulus value helpers."""
import re
import tkinter as tk
from tkinter import ttk, messagebox
from . import patcher as P
from .dialogs import dialog_body, place_dialog, preview_box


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


def constrain(a, row=None):
    rows = [row] if row is not None else a.t_stim.selected()
    if not rows:
        return a.log("请先选择一行或多行激励")
    win = tk.Toplevel(a.root)
    sigs=[r.vars['sig'].get() for r in rows]
    widths={a.widths.get(n) for n in sigs}
    width=next(iter(widths)) if len(widths)==1 else None
    selection = sigs[0] if len(rows)==1 else f"已选 {len(rows)} 行"
    box = dialog_body(win, "约束助手", f"{selection}   /   {width or '混合或未知'} bit",
                      lambda: apply(), "应用到选中行")
    ttk.Label(box, text="随机类型与取值", style="CardTitle.TLabel").pack(anchor="w")
    typ=tk.StringVar(value=rows[0].vars['typ'].get() or 'fixed')
    val=tk.StringVar(value=rows[0].vars['val'].get())
    ttk.Combobox(box,textvariable=typ,values=P.RANDOM_TYPES,state='readonly').pack(fill='x',pady=6)
    field=ttk.Entry(box,textvariable=val,width=44,font='TkFixedFont')
    field.pack(fill='x')
    bar=ttk.Frame(box, style="Card.TFrame")
    bar.pack(fill='x',pady=6)
    def preset(k,s):
        typ.set(k)
        val.set(s)
    choices=[("全零","fixed","'0"),("全一","fixed","'1"),("有效率 90%","dist","0:10, 1:90")]
    if width:
        choices += [("边界","inside",f"0, 1, {2**width-1}"),("交替","fixed",f"{width}'b"+('10'*width)[:width])]
    for title,k,s in choices:
        ttk.Button(bar,text=title,width=0,command=lambda k=k,s=s:preset(k,s)).pack(side="left",padx=2)
    pair=ttk.Frame(box,style="Card.TFrame")
    pair.pack(fill="x", pady=4)
    left,right=ttk.Entry(pair,width=10),ttk.Entry(pair,width=10)
    pair_label=ttk.Label(pair, style="Card.TLabel")
    left.pack(side="left")
    pair_label.pack(side="left",padx=5)
    right.pack(side="left")
    def append():
        x,y=left.get().strip(),right.get().strip()
        if typ.get() not in ("dist","inside") or not x:
            return
        if typ.get()=="dist" and not y:
            return
        item=(f"[{x}:{y}]" if y else x) if typ.get()=="inside" else f"{x}:{y}"
        val.set(", ".join(filter(None,[val.get().strip().strip("()"),item])))
        left.delete(0,'end')
        right.delete(0,'end')
    add = ttk.Button(pair,text="追加一项",command=append)
    add.pack(side="right")
    ttk.Label(box, text="约束预览", style="CardTitle.TLabel").pack(anchor="w", pady=(8,0))
    view = preview_box(box, 6)
    def show(text):
        view.configure(state="normal")
        view.delete("1.0", "end")
        view.insert("1.0", text)
        view.configure(state="disabled")

    def preview(*_):
        k,s=typ.get(),val.get().strip()
        for widget in (left, right, add):
            widget.state(["!disabled" if k in ("dist", "inside") else "disabled"])
        pair_label.configure(text="权重" if k=="dist" else "至")
        field.configure(state="disabled" if k=="rand" else "normal")
        try:
            shown="'h"+s[2:] if k=="fixed" and re.fullmatch(r"0x[\da-fA-F]+",s) else s
            lines=P.gen_stim_constraints([dict(sig=sigs[0],typ=k,val=shown)],a.input_set)
            if k=='fixed' and re.fullmatch(r"\d+|0x[\da-fA-F]+",s):
                v=int(s,16 if s.startswith('0x') else 10)
                lines.append(f"DEC  {v}     HEX  {v:X}     BIN  {v:b}")
            if k=="dist":
                pairs=[p.split(':') for p in s.strip("()").split(',')]
                if all(len(x)==2 and all(t.strip().isdigit() for t in x) for x in pairs):
                    total=sum(int(w) for _,w in pairs)
                    if total:
                        lines.extend(f"{x}    {int(w)/total:.1%}" for x,w in pairs)
            show('\n'.join(lines))
        except (P.PatchError,ValueError) as ex:
            show(str(ex))
    def apply():
        k,s=typ.get(),val.get().strip()
        if k=='rand':
            s=''
        if k=='fixed' and re.fullmatch(r'0x[\da-fA-F]+',s):
            s="'h"+s[2:]
        try:
            P.gen_stim_constraints([dict(sig=n,typ=k,val=s) for n in sigs],a.input_set)
        except P.PatchError as ex:
            return messagebox.showerror('约束有误',str(ex),parent=win)
        a.t_stim.update_rows((r, dict(typ=k, val=s)) for r in rows)
        win.destroy()
    for v in (typ,val):
        v.trace_add('write',preview)
    preview()
    place_dialog(win, a.root, modal=True)
    return win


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
        return f"{d['sig']}    {a.widths.get(d['sig']) or '?'} bit\n\n"+"\n".join(P.gen_stim_constraints([d],a.input_set))
    def model(r):
        kind = r.vars['kind'].get()
        from .workbench import rm_checks
        checks = rm_checks(r.extra.get("rm_code") or "")[1]
        meta = r.extra.get("meta") or {}
        overrides = []
        for item in r.extra.get("custom", []):
            sig = item["sig"]
            owner = (meta.get("parent_sources", {}).get(sig, {}).get("class")
                     if meta.get("inherited_values", {}).get(sig) == item["val"] else None)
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


def stim_buttons(app):
    """Action columns share one Treeview, regardless of row count."""
    from .signals import literal, patterns, popup, ask_value

    def choose(row, action):
        name = row.vars["sig"].get()
        if name not in app.input_set:
            return app.log("请先选择有效输入信号")
        width = app.widths.get(name)

        def apply(typ, val):
            app.record_history()
            app.t_stim.update_rows([(row, dict(typ=typ, val=val))])
            app.record_history()

        def custom():
            val = ask_value(app.root, name, width)
            if val:
                apply("fixed", val)

        if action == "随机":
            apply("rand", "")
        elif action in ("0", "1"):
            apply("fixed", literal(width, int(action)))
        else:
            presets = [(label, "fixed", v) for label, v in patterns(width)]
            if width == 1:
                presets += [(f"有效率 {i}%", "dist", f"0:{100-i}, 1:{i}") for i in (10, 50, 90)]
            elif width:
                presets.append(("边界值随机", "inside", f"0, 1, {width}'h{2**width-1:x}"))
            items = [(label, value[:18], lambda t=typ, v=value: apply(t, v))
                     for label, typ, value in presets]
            items += [("指定值…", "", custom), ("高级约束…", "", lambda: constrain(app, row))]
            popup(app.t_stim.tree, name, items)

    return [dict(key=key, title=title, width=width, kind="button", menu=key=="more", text=lambda _, k=label:k,
                 command=lambda r, k=label:choose(r,k))
            for key,title,label,width in (("zero","置 0","0",6), ("one","置 1","1",6),
                                          ("rand","随机","随机",7), ("more","更多","更多",8))]
