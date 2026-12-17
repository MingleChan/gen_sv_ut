# -*- coding: utf-8 -*-
"""Non-modal secondary popups (file editor, custom signals table, RM function editor)."""

import pathlib
import re
import textwrap
import tkinter as tk
from tkinter import messagebox, ttk
from typing import Any, Callable, Dict, List, Optional, Tuple

from . import patcher as P
from .syntax import LANG_LABELS, SYNTAX_COLORS, SyntaxHighlighter, detect_lang
from .theme import PAL, sym
from .completion import RMCompletion
from .rm_symbols import project_macros
from .widgets import Row
from .signals import Overrides
from .dialogs import place_dialog


class PopupManager:
    """Tracks non-modal secondary popups: re-focuses duplicates, auto-saves on close."""

    def __init__(self, root: tk.Tk):
        self.root = root
        self._popups: Dict[Any, Any] = {}

    def _reuse(self, key: Any) -> bool:
        ent = self._popups.get(key)
        if key is not None and ent is not None:
            ent[0].deiconify()
            ent[0].lift()
            ent[0].focus_set()
            return True
        return False

    def close_all(self, *, include_files=True):
        for key, (_, close) in list(self._popups.items()):
            if include_files or not key or key[0] != "file":
                if close() is False:
                    return False
        return True

    def destroy_keys(self, keys):
        for key in keys:
            ent = self._popups.pop(key, None)
            if ent is not None:
                ent[0].destroy()

    def show_source(self,path,line=1,needle=None,owner=None):
        path=pathlib.Path(path)
        try:
            code=path.read_text(encoding="utf8",errors="replace")
        except OSError as exc:
            return messagebox.showerror("无法读取",str(exc),parent=owner or self.root)
        win=tk.Toplevel(self.root)
        win.withdraw()
        win.title(f"{path}  ·  只读")
        text=tk.Text(win,font="TkFixedFont",width=105,wrap='none')
        for axis,side in [('y','right'),('x','bottom')]:
            bar=ttk.Scrollbar(win,orient='vertical' if axis=='y' else 'horizontal',command=getattr(text,axis+'view'))
            bar.pack(side=side,fill=axis)
            text.configure(**{axis+'scrollcommand':bar.set})
        text.pack(fill="both",expand=True)
        text.insert("1.0",code)
        pos=(text.search(needle,"1.0") if needle else None) or f"{line}.0"
        text.tag_configure("match",background="#FFE597",foreground="#172033")
        text.tag_add("match",pos+" linestart",pos+" lineend")
        text.configure(state="disabled")
        place_dialog(win, owner or self.root)
        text.see(pos)

    def search_project(self,root,initial=""):
        win=tk.Toplevel(self.root)
        win.withdraw()
        win.title("搜索工程  /  双击定位")
        bar=ttk.Frame(win,padding=6)
        bar.pack(fill="x")
        q=tk.StringVar(value=initial)
        results=tk.Listbox(win,font="TkFixedFont",width=96,height=22)
        results.pack(fill="both",expand=True)
        hits=[]
        def search(*_):
            hits.clear()
            results.delete(0,'end')
            needle=q.get().strip()
            if not needle:
                return
            files=[root/'sim/Makefile',pathlib.Path(self.rtl)]
            for area in ('tb','rtl'):
                files.extend(f for f in (root/area).rglob('*') if f.suffix in ('.v','.sv','.svh','.vh','.f'))
            for path in files:
                try:
                    with path.open(encoding="utf8",errors="replace") as fp:
                        for i,line in enumerate(fp,1):
                            if needle in line:
                                results.insert('end',f"{path.name}:{i}    {line.strip()[:180]}")
                                hits.append((path,i))
                                if len(hits)>=500:
                                    return
                except OSError:
                    continue
        ttk.Button(bar,text="搜索",command=search).pack(side="right")
        field=ttk.Entry(bar,textvariable=q)
        field.pack(fill="x",expand=True)
        field.bind("<Return>",search)
        place_dialog(win, self.root)
        field.focus_set()
        results.bind("<Double-1>",lambda _:self.show_source(*hits[results.curselection()[0]], owner=win) if results.curselection() else None)
        search()

    def signals(self,parent,t,initial):
        pane=ttk.Frame(parent,padding=5)
        parent.add(pane, width=230, minsize=150, stretch="never")
        q=tk.StringVar()
        ttk.Label(pane,text="信号   /   双击插入").pack(anchor="w")
        ttk.Entry(pane,textvariable=q).pack(fill="x",pady=4)
        source=tk.StringVar(value="win[0]" if "calc_multicycle" in initial else "in_txn")
        if source.get()=="win[0]":
            ttk.Combobox(pane,textvariable=source,values=[f"win[{i}]" for i in range(16)]).pack(fill="x")
        signals=tk.Listbox(pane,selectmode="extended",exportselection=False,font="TkFixedFont",
                           bg=PAL["card"],fg=PAL["fg"],borderwidth=0)
        visible=[]
        def update(*_):
            visible.clear()
            signals.delete(0,'end')
            for prefix,names in [('IN',self.inputs),('OUT',self.outputs)]:
                for name in names:
                    if q.get().lower() in name.lower():
                        visible.append((prefix,name))
                        signals.insert('end',f"{prefix:<4} {name}")
        def insert(_):
            if signals.curselection():
                kind,n=visible[signals.curselection()[0]]
                t.insert('insert',(source.get() if kind=='IN' else "exp_txn")+"."+n)
                t.focus_set()
        def masks():
            body=P._mask_sv_comments(t.get('1.0','end'))
            lines=[]
            for idx in signals.curselection():
                kind,n=visible[idx]
                if kind=="OUT" and not re.search(rf"\bcheck_{re.escape(n)}\b",body):
                    lines.append(f"exp_txn.check_{n} = 1'b1;")
            if lines:
                t.insert('insert',"\n    ".join(lines))
                t.focus_set()
            else:
                messagebox.showinfo("插入检查","请选中尚未引用检查掩码的输出信号",parent=parent)
        ttk.Button(pane,text="插入选中输出的检查",command=masks).pack(side="bottom",fill="x")
        sb=ttk.Scrollbar(pane,command=signals.yview)
        horizontal = ttk.Scrollbar(pane, orient="horizontal", command=signals.xview)
        horizontal.pack(side="bottom", fill="x")
        signals.configure(yscrollcommand=sb.set, xscrollcommand=horizontal.set)
        sb.pack(side="right",fill="y")
        signals.pack(fill="both",expand=True)
        signals.bind("<Double-1>",insert)
        q.trace_add('write',update)
        update()

    def open_text(self, title: str, initial: str, on_close: Callable[[str], None],
                  tip: str = "", key: Any = None, lang: str = "",
                  extra_btn: Optional[Tuple[str, Callable[[tk.Toplevel], None]]] = None,
                  macros=(), rtype="", owner=None):
        if self._reuse(key):
            return
        win = tk.Toplevel(self.root)
        win.withdraw()
        win.title(title)
        win.configure(bg=PAL["bg"])

        top = ttk.Frame(win, style="Head.TFrame")
        top.pack(fill="x")
        ttk.Label(top, text=tip or f"{title}（关闭窗口或点击右侧按钮自动保存）",
                  style="Tip.TLabel",width=1).pack(side="left", fill="x", expand=True)
        btn_save = ttk.Button(top, text=sym("✓ ") + "保存并关闭", style="Primary.TButton")
        btn_save.pack(side="right", padx=8, pady=4)
        if extra_btn is not None:
            ttk.Button(top, text=extra_btn[0], command=lambda: extra_btn[1](win)).pack(side="right", padx=(0, 4), pady=4)
        if lang in LANG_LABELS:
            ttk.Label(top, text=LANG_LABELS[lang], style="Badge.TLabel").pack(side="right", padx=(0, 4), pady=4)
        tk.Frame(win, bg=PAL["border"], height=1).pack(fill="x")

        tools = ttk.Frame(win)
        tools.pack(fill="x",padx=8,pady=(6,0))
        is_rm = isinstance(key,tuple) and key[0]=="rm"
        if is_rm:
            split = tk.PanedWindow(win, orient="horizontal", sashwidth=7, sashcursor="sb_h_double_arrow",
                                   bg=PAL["border"], bd=0, relief="flat")
            split.pack(fill="both", expand=True, padx=8, pady=8)
            fr = ttk.Frame(split, style="Card.TFrame")
        else:
            fr = ttk.Frame(win, style="Card.TFrame")
            fr.pack(fill="both", expand=True, padx=8, pady=8)
        t = tk.Text(
            fr, wrap="none", font="TkFixedFont", undo=True, bg="#FFFFFF", fg=PAL["fg"],
            relief="solid", bd=1, highlightbackground=PAL["border"], highlightthickness=0,
            padx=8, pady=6, spacing1=1, spacing3=1, selectbackground="#BFDBFE",
        )
        vs = ttk.Scrollbar(fr, orient="vertical", command=t.yview)
        hs = ttk.Scrollbar(fr, orient="horizontal", command=t.xview)
        t.configure(yscrollcommand=vs.set, xscrollcommand=hs.set)
        vs.pack(side="right", fill="y")
        hs.pack(side="bottom", fill="x")
        gutter = tk.Canvas(fr, width=48, bg=PAL["head"],highlightthickness=0)
        gutter.pack(side="left",fill="y")
        def lines(*args):
            vs.set(*args)
            gutter.delete("all")
            idx = t.index("@0,0")
            while (pos := t.dlineinfo(idx)) is not None:
                gutter.create_text(42,pos[1]+pos[3]/2,anchor="e",font="TkFixedFont",
                                   fill=PAL["muted"],text=idx.split('.')[0])
                idx = t.index(idx+" +1line")
        t.configure(yscrollcommand=lines)
        t.pack(side="left", fill="both", expand=True)
        find, repl = ttk.Entry(tools,width=12), ttk.Entry(tools,width=12)
        def search(replace=False):
            word = find.get()
            if not word:
                return
            if replace and t.tag_ranges("sel") and t.get("sel.first","sel.last")==word:
                t.replace("sel.first","sel.last",repl.get())
            start = t.search(word,"insert",stopindex="end") or t.search(word,"1.0",stopindex="end")
            t.tag_remove("sel","1.0","end")
            if start:
                end = f"{start}+{len(word)}c"
                t.tag_add("sel",start,end)
                t.mark_set("insert",end)
                t.see(start)
            else:
                win.bell()
        for field, label, action in [(find,"查找",search),(repl,"替换",lambda:search(True))]:
            field.pack(side="left")
            ttk.Button(tools,text=label,width=0,command=action).pack(side="left",padx=(2,6))
            field.bind("<Return>",lambda e,fn=action:fn())
        win.bind("<Control-f>",lambda _:find.focus_set())
        completion = None
        dark = tk.BooleanVar(value=getattr(self,"dark",False))
        def indent(event):
            if completion and completion.menu is not None and completion.accept(event):
                return "break"
            if completion:
                completion.hide()
            prefix = re.match(r"[ \t]*",t.get("insert linestart","insert"))[0]
            t.insert("insert","\n"+prefix)
            t.see("insert")
            return "break"
        if lang=="sv":
            t.bind("<Return>",indent)
            t.bind("<KP_Enter>",indent)
        if is_rm:
            outs = getattr(self,"outputs",[])
            inputs = getattr(self,"inputs",[])
            self.signals(split,t,initial)
            split.add(fr, minsize=300, stretch="always")
            completion = RMCompletion(t, inputs, outs, "calc_multicycle" in initial, dark,
                                      macros=macros, params=getattr(self, "params", ()), rtype=rtype)
            ttk.Label(tools, text="自动提示    Tab / Enter 补全    Esc 取消").pack(side="left", padx=8)
        from tkinter import simpledialog,font
        def goto(_):
            n=simpledialog.askinteger("跳转","行号",minvalue=1,parent=win)
            if n:
                t.mark_set("insert",f"{n}.0")
                t.see("insert")
            return "break"
        def comment(_):
            first,last=t.tag_ranges("sel") or (t.index("insert"),)*2
            lo=int(str(first).split('.')[0])
            hi=int(str(last).split('.')[0])
            if hi>lo and str(last).endswith('.0'):
                hi-=1
            prefix="//" if lang=="sv" else "#"
            code=t.get(f"{lo}.0",f"{hi}.end").split("\n")
            remove=all(line.startswith(prefix) for line in code)
            t.replace(f"{lo}.0",f"{hi}.end","\n".join(line[len(prefix):] if remove else prefix+line for line in code))
            t.tag_add("sel",f"{lo}.0",f"{hi}.end")
            return "break"
        fixed=font.nametofont("TkFixedFont").copy()
        t.configure(font=fixed)
        def zoom(e):
            fixed.configure(size=min(24,max(7,fixed.cget('size')+(1 if e.delta>0 else -1))))
            lines(*t.yview())
            return "break"
        def highlight(_=None):
            t.tag_remove("line","1.0","end")
            t.tag_add("line","insert linestart","insert lineend+1c")
            t.tag_lower("line")
            t.tag_remove("braces","1.0","end")
            pos=t.index("insert")
            for idx in (pos,t.index("insert-1c")):
                char=t.get(idx)
                if char not in ("(",")","[","]","{","}"):
                    continue
                pairs="()[]{}"
                step=1 if pairs.index(char)%2==0 else -1
                other=pairs[pairs.index(char)+step]
                text=t.get(idx,idx+"+4096c") if step==1 else t.get(idx+"-4096c",idx+"+1c")[::-1]
                depth=0
                for offset,c in enumerate(text):
                    depth+=(c==char)-(c==other)
                    if depth==0:
                        t.tag_add("braces",idx)
                        t.tag_add("braces",f"{idx}{step*offset:+d}c")
                        break
                break
        t.tag_configure("braces",background="#136AA3",foreground="white")
        t.bind("<Control-MouseWheel>",zoom)
        t.bind("<Control-g>",goto)
        t.bind("<Control-slash>",comment)
        for ev in ("<KeyRelease>","<ButtonRelease-1>"):
            t.bind(ev,highlight)
        t.insert("1.0", initial)
        t.edit_reset()
        t.edit_modified(False)
        if lang:
            t._highlighter = SyntaxHighlighter(t, lang)

        def recolor():
            if completion:
                completion.hide()
            self.dark = dark.get()
            t.tag_configure("line",background="#2B394F" if self.dark else "#F1F5F9")
            bg, fg = (PAL["term_bg"],PAL["term_fg"]) if self.dark else ("#FFFFFF","#202938")
            t.configure(bg=bg,fg=fg,insertbackground=fg,selectforeground="white",selectbackground=PAL["primary"])
            for tag, color in SYNTAX_COLORS.items():
                if self.dark:
                    color = "#" + "".join(f"{120+int(color[i:i+2],16)//2:02x}" for i in (1,3,5))
                t.tag_configure("syn_"+tag,foreground=color)
        ttk.Checkbutton(tools,text="深色",variable=dark,command=recolor).pack(side="right")
        recolor()

        def close():
            content = t.get("1.0", "end-1c")
            if on_close(content) is False:
                return False
            self._popups.pop(key, None)
            win.destroy()
        win.bind("<Control-s>",lambda _:close())
        btn_save.configure(command=close)
        win.protocol("WM_DELETE_WINDOW", close)
        self._popups[key] = (win, close)
        place_dialog(win, owner or self.root, width=1240, height=650)
        t.focus_set()

    def edit_file(self, out_dir: pathlib.Path, rel: str, log_fn: Callable[[str], None], owner=None):
        key = ("file", rel)
        if self._reuse(key):
            return
        path = out_dir / rel
        if not path.is_file():
            messagebox.showerror("文件不存在", str(path), parent=owner or self.root)
            log_fn(f"打开 {rel} 失败: 文件不存在")
            return
        try:
            text = path.read_text(encoding="utf-8").replace("\r\n", "\n")
        except (OSError, UnicodeDecodeError) as ex:
            messagebox.showerror("读取失败", str(ex), parent=owner or self.root)
            return
        log_fn(f"打开 {rel}")

        def save(content: str):
            if content == text:
                log_fn(f"关闭 {rel} (无修改)")
                return
            try:
                with open(path, "w", encoding="utf-8", newline="\n") as f:
                    f.write(content)
                log_fn(f"保存 {rel}")
            except OSError as ex:
                messagebox.showerror("写入失败", str(ex), parent=self._popups[key][0])
                log_fn(f"保存 {rel} 失败: {ex}")
                return False
        self.open_text(f"编辑 {rel}", text, save, key=key, lang=detect_lang(rel), owner=owner)

    def _max_custom_height(self) -> int:
        sh = self.root.winfo_screenheight()
        if sh <= 0:
            sh = 900
        return max(300, min(620, sh - 120, int(sh * 0.72)))

    def edit_custom(self, case_row: Row, in_sigs: List[str],
                    on_saved: Callable[[], None], log_fn: Callable[[str], None],
                    out_dir: Optional[pathlib.Path] = None):
        key = ("custom", id(case_row))
        if self._reuse(key):
            return
        name = case_row.vars["name"].get() or "(未命名)"
        meta = case_row.extra.get("meta") or {}
        is_ext = (meta.get("origin") == "external")
        src_rel = meta.get("source_file") or ""
        win = tk.Toplevel(self.root)
        win.withdraw()
        win.title(f"自定义信号 - {name}")
        win.minsize(560, 300)
        win.configure(bg=PAL["bg"])

        top = ttk.Frame(win, style="Head.TFrame")
        top.pack(fill="x")
        if is_ext and src_rel:
            parent_cls = meta.get("parent_class") or ""
            inh = f" ({meta.get('class_name') or name} extends {parent_cls})" if parent_cls else ""
            tip_txt = f"手写来源: {src_rel}{inh} | 对应 customize_txn()，关闭自动保存"
        else:
            tip_txt = "对应 customize_txn()，关闭窗口自动保存"
        ttk.Label(top, text=tip_txt, style="Tip.TLabel",width=1).pack(side="left", fill="x", expand=True)
        btn_save = ttk.Button(top, text=sym("✓ ") + "保存并关闭", style="Primary.TButton")
        btn_save.pack(side="right", padx=8, pady=4)
        if is_ext and src_rel and out_dir is not None:
            ttk.Button(
                top, text="打开源文件",
                command=lambda: self.edit_file(out_dir, src_rel, log_fn, owner=win),
            ).pack(side="right", padx=(0, 4), pady=4)
        tk.Frame(win, bg=PAL["border"], height=1).pack(fill="x")

        editor = Overrides(win, in_sigs, self.widths, case_row.extra["custom"], meta)
        editor.pack(fill="both", expand=True, padx=10, pady=8)
        win.update_idletasks()
        width = min(max(win.winfo_reqwidth(), 740), win.winfo_screenwidth()-40)
        height = min(max(win.winfo_reqheight(), 350), self._max_custom_height())
        place_dialog(win, self.root, width=width, height=height)

        def close():
            data = editor.data()
            self._popups.pop(key, None)
            win.destroy()
            case_row.extra["custom"] = data
            on_saved()
            log_fn(f"用例 '{name}': 保存自定义信号 ({len(data)} 项)")
        win.bind("<Control-s>",lambda _:close())
        btn_save.configure(command=close)
        win.protocol("WM_DELETE_WINDOW", close)
        self._popups[key] = (win, close)

    def edit_rm(self, case_row: Row, kind: str, instr: Optional[Dict[str, Any]],
                on_saved: Callable[[], None], log_fn: Callable[[str], None],
                out_dir: Optional[pathlib.Path] = None):
        key = ("rm", id(case_row))
        if self._reuse(key):
            return
        meta = case_row.extra.get("meta") or {}
        is_ext = (meta.get("origin") == "external")
        rtype, n, multi_out, fn = P.infer_rm_for_case(instr, meta)
        default = textwrap.dedent(P.default_rm_code(rtype, kind or "-", multi_out))
        cur = textwrap.dedent(case_row.extra["rm_code"] or default)
        base = case_row.vars["name"].get().strip() or "?"
        if not is_ext:
            base = base.lower()

        rm_file = meta.get("rm_file") or meta.get("source_file") or ""
        rm_def_cls = meta.get("rm_def_class") or ""
        if is_ext and rm_file:
            shared_tag = " [共享RM]" if meta.get("rm_shared") else ""
            cls_tag = f" ({rm_def_cls})" if rm_def_cls else ""
            tip = f"手写来源: {rm_file}{cls_tag}{shared_tag} | 编辑 {fn}（关闭自动保存）"
        else:
            tip = (
                f"指令 '{kind or '全部'}' {sym('→', '->')} dut_rm_{rtype}"
                + (f" #({n})" if n else "")
                + f"，编辑 {fn} 整个函数（关闭窗口自动保存）"
            )
        extra_btn = None
        if is_ext and rm_file and out_dir is not None:
            extra_btn = ("打开源文件", lambda win: self.edit_file(out_dir, rm_file, log_fn, owner=win))
        log_fn(f"打开用例 '{base}' 的 RM判定 ({fn})")

        def save(content: str):
            case_row.extra["rm_code"] = "" if textwrap.dedent(content).strip() == default.strip() else content
            on_saved()
            log_fn(f"用例 '{base}': 保存 RM判定 ({fn})")
        self.open_text(
            f"RM判定 - {base} / {kind or '全部'}", cur, save, tip, key=key, lang="sv",
            extra_btn=extra_btn, macros=project_macros(out_dir, rm_file, rm_def_cls), rtype=rtype
        )
