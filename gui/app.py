# -*- coding: utf-8 -*-
"""Main window coordinator and entry point for gen_sv_ut tkinter GUI (stdlib only)."""

import copy
import difflib
import pathlib
import re
import sys
import tkinter as tk
from tkinter import messagebox, ttk
from typing import Any, Dict, List, Optional

from . import config as C
from . import patcher as P
from . import sync as S
from . import workbench as W
from .popups import PopupManager
from .runner import MakeRunner
from .theme import PAL, make_card, reinforce_style_fonts, setup_fonts, sym
from .widgets import GridTable, OutputPanels, Row, ScrollableFrame, ToolTip


class App:
    def __init__(self, root: tk.Tk, out_dir: pathlib.Path, cfg: Dict[str, Any]):
        self.root, self.out_dir, self.cfg = root, out_dir, cfg
        self.dut, self.gui = cfg["dut"], cfg["gui"]
        self.in_sigs, self.all_sigs = P.signal_names(self.dut)
        self.loading = False
        self._keep: List[Any] = []
        self.history, self.future = [], []
        self.pending = None
        self.popups = PopupManager(root)
        self.popups.dark = self.gui.get("dark_editor",False)
        self.popups.inputs = self.in_sigs
        self.popups.outputs = [p["name"] for p in self.dut["ports"] if p["direction"] != "input"]
        root.title(f"gen_sv_ut GUI - {self.dut['module']}")
        root.minsize(1060, 620)
        self._build()
        self.runner = MakeRunner(
            root,
            log_fn=self.log,
            term_fn=self.outputs.append_term,
            on_busy=self._busy,
        )
        self._load()
        self._refresh_run_cases()
        reinforce_style_fonts(root)
        w,h = self.gui.get("window", (1200,800))
        root.geometry(f"{min(w,root.winfo_screenwidth())}x{min(h,root.winfo_screenheight()-75)}")
        self.tables = [self.t_instr,self.t_stim,self.t_case]
        for table in self.tables:
            table.bind("<<RowsChanged>>",self._fit)
        self.in_cond.trace_add("write",self._fit)
        for key, action in [("<Control-s>",self.save_config), ("<Control-g>",self.on_generate),
                            ("<Control-z>",self.undo), ("<Control-y>",lambda:self.undo(True)),
                            ("<F5>",lambda:self.run_make("all")), ("<F6>",lambda:self.run_make("comp")),
                            ("<F7>",lambda:self.run_make("sim")), ("<Shift-F5>",self.runner.cancel)]:
            root.bind(key,lambda e,fn=action:fn())
        self.check()
        root.protocol("WM_DELETE_WINDOW", self.on_close)

    @staticmethod
    def _param_val(p) -> str:
        t = p.get("text", "")
        return t.split("=", 1)[1].strip() if "=" in t else ""

    @staticmethod
    def _port_width(p) -> str:
        dims = re.findall(r"\[[^\]]*\]", p.get("text", ""))
        return " ".join(dims) if dims else "1"

    def toggle_output(self):
        if self.outputs.winfo_manager():
            self.outputs.pack_forget()
            self.bottom.update_idletasks()
            self.v_pane.sashpos(0, self.v_pane.winfo_height()-self.bottom.winfo_reqheight())
        else:
            self.outputs.pack(fill="both",expand=True)
            self.bottom.update_idletasks()
            self.v_pane.sashpos(0, max(160,self.v_pane.winfo_height()-self.bottom.winfo_reqheight()))

    def _busy(self, busy):
        self.btn_run.state(["disabled"] if busy else ["!disabled"])
        if not busy:
            self.refresh_results()

    def _fit(self, *_):
        if not self.loading and hasattr(self,"tables"):
            if self.pending:
                self.root.after_cancel(self.pending)
            self.pending = self.root.after(250,self.check)

    def check(self):
        if self.pending:
            self.root.after_cancel(self.pending)
            self.pending = None
        state = [self.in_cond.get(), *(table.get_data() for table in self.tables)]
        if not self.history or state != self.history[-1]:
            self.history.append(state)
            self.history = self.history[-30:]
            self.future.clear()
        _, instrs, stim, cases = state
        note = []
        text = ""
        try:
            text, note = W.timing(instrs)
            P.gen_stim_constraints(stim, set(self.in_sigs))
            names = set()
            kinds = set(self._kind_names())
            for c in cases:
                if (c.get('meta') or {}).get('origin') != 'external':
                    name = P.case_names(c['name'])[1]
                    if name in names:
                        note.append(f"重复用例 {name}")
                    names.add(name)
                    if c["kind"] and c["kind"] not in kinds:
                        note.append(f"{name} 请核对指令类型")
                    if not re.search(r'\bcheck_\w+\s*=', P._mask_sv_comments(c['rm_code'] or '')):
                        note.append(f"{name} 请核对 RM 比对掩码")
        except (P.PatchError, ValueError) as ex:
            note.append(str(ex))
        self.timeline.configure(text=text)
        self.diagnostics = note
        self.status.configure(text=f"{len(instrs)} 指令    {len(stim)} 激励    {len(cases)} 用例     "
                              + ((f"{len(note)} 条提示（点击查看）   "+note[0]) if note else "Ctrl+D 复制行     Ctrl+Z / Y 撤销 / 重做     Ctrl+S 保存     F5 编译运行"),
                              foreground="#B45309" if note else PAL["muted"])

    def undo(self, redo=False):
        if self.popups._popups:
            return self.log("请先关闭编辑窗口，再撤销或重做")
        self.check()
        if redo and self.future:
            self.history.append(self.future.pop())
        elif not redo and len(self.history)>1:
            self.future.append(self.history.pop())
        else:
            return
        self.loading = True
        try:
            cond,*rows = self.history[-1]
            self.in_cond.set(cond)
            for table, data in zip(self.tables,rows):
                table.set_data(data)
        finally:
            self.loading = False
        self.check()

    def _on_row_added(self, msg: str, row: Row):
        self.log(msg)
        if not self.loading:
            target = row.del_btn or next(iter(row.widgets.values()), None)
            self.root.after_idle(lambda w=target: self.pages[self.tabs.index("current")-1].see_widget(w) if w.winfo_exists() else None)

    # ------------------------------------------------------------ layout
    def _build(self):
        r = self.root
        self.top_bar = ttk.Frame(r)
        self.top_bar.pack(side="top", fill="x", padx=10, pady=(10, 6))
        self._build_header_card(self.top_bar)

        self.v_pane = ttk.PanedWindow(r, orient="vertical")
        self.v_pane.pack(side="top", fill="both", expand=True, padx=10, pady=(0, 10))

        self.tabs = ttk.Notebook(self.v_pane)
        pages = [ttk.Frame(self.tabs, padding=6) for _ in range(5)]
        for page, name in zip(pages, ["DUT 端口", "指令与时序", "随机激励", "用例与 RM", "回归结果"]):
            self.tabs.add(page, text=name)
        self.port_tree = W.ports(self,pages[0])
        self.pages = [ScrollableFrame(page) for page in pages[1:4]]
        for area in self.pages:
            area.pack(fill="both",expand=True)
        self._build_tables(*(area.inner for area in self.pages))
        self.timeline = ttk.Label(self.pages[0].inner, font="TkFixedFont", style="Card.TLabel",padding=10)
        self.timeline.pack(fill="x")
        ttk.Label(self.pages[0].inner, text="I 输入    O 输出    从包首拍 0 开始预览 16 拍    输入拍数为 0 时由 RM 构造参数决定").pack(anchor="w",pady=5)
        self.refresh_results = W.results(self,pages[4])

        self.bottom = ttk.Frame(self.v_pane)
        self.status = ttk.Label(self.bottom, padding=(6,4), width=1)
        self.status.pack(fill="x")
        self.status.bind("<Button-1>",lambda _: messagebox.showinfo("配置提示","\n".join(self.diagnostics),parent=r)
                         if self.diagnostics else None)
        self._build_action_bar(self.bottom)
        self.outputs = OutputPanels(self.bottom)
        self.outputs.pack(fill="both", expand=True)

        self.v_pane.add(self.tabs, weight=1)
        self.v_pane.add(self.bottom, weight=0)

    def _build_header_card(self, parent):
        c_hdr = make_card(parent)
        c_hdr.pack(fill="x")
        hdr = ttk.Frame(c_hdr, style="Card.TFrame")
        hdr.pack(fill="x", padx=8, pady=7)
        ttk.Label(hdr, text="UT 工程", style="Badge.TLabel").pack(side="left", padx=(0, 8))
        ttk.Label(hdr, text="路径", style="CardMuted.TLabel").pack(side="left", padx=(0, 4))
        v_dir = tk.StringVar(value=str(self.out_dir))
        self._keep.append(v_dir)
        ttk.Entry(hdr, textvariable=v_dir, state="readonly", font="TkFixedFont").pack(
            side="left", fill="x", expand=True, padx=(0, 10),
        )
        ttk.Label(hdr, text="Module", style="CardMuted.TLabel").pack(side="left", padx=(0, 4))
        v_mod = tk.StringVar(value=self.dut["module"])
        self._keep.append(v_mod)
        ttk.Entry(hdr, textvariable=v_mod, state="readonly", style="Mod.TEntry", width=18).pack(
            side="left", padx=(0, 10),
        )
        ttk.Button(
            hdr, text=sym("✎ ") + "编辑 rtl/rtl.f",
            command=lambda: self.popups.edit_file(self.out_dir, "rtl/rtl.f", self.log),
        ).pack(side="left", padx=(0, 5))
        ttk.Button(
            hdr, text=sym("⚙ ") + "编辑 sim/Makefile",
            command=lambda: self.popups.edit_file(self.out_dir, "sim/Makefile", self.log),
        ).pack(side="left")

    def _build_cond_card(self, parent):
        c_cond = make_card(parent)
        c_cond.pack(fill="x", pady=(0, 6))
        f_cond = ttk.Frame(c_cond, style="Card.TFrame")
        f_cond.pack(fill="x", padx=8, pady=6)
        lbl_cond = ttk.Label(f_cond, text="输入采样条件", style="CardTitle.TLabel", width=12)
        lbl_cond.pack(side="left", padx=(0, 6))
        ToolTip(lbl_cond, "直接写输入端口名（如 vld_i === 1'b1），生成代码时自动补 vif.mon_cb. 并以 && 追加到 is_in_handshake")
        self.in_cond = tk.StringVar()
        ttk.Entry(f_cond, textvariable=self.in_cond, font="TkFixedFont").pack(side="left", fill="x", expand=True)

        ttk.Button(f_cond,text="撤销",command=self.undo).pack(side="left",padx=4)
        ttk.Button(f_cond,text="重做",command=lambda:self.undo(True)).pack(side="left")
        self.mode = tk.StringVar()
        ttk.Label(f_cond, text="运行模式", style="CardTitle.TLabel").pack(side="left", padx=8)
        ttk.Combobox(f_cond, textvariable=self.mode, state="readonly", width=10,
                     values=("debug", "normal", "fast", "coverage")).pack(side="left")
        ttk.Button(f_cond, text="预览差异", command=self.preview).pack(side="left", padx=8)

    def _build_tables(self, parent, stim, cases):
        c_instr = make_card(parent)
        c_instr.pack(fill="x", pady=(0, 6))
        self.t_instr = GridTable(
            c_instr,
            [
                {"key": "name", "title": "指令类型名", "kind": "entry", "width": 16,
                 "tip": "指令类型名(字母/数字/下划线)，同时是RM期望/monitor实际的scb比对通道名"},
                {"key": "beats", "title": "输入拍数", "kind": "entry", "width": 8,
                 "tip": "该指令的输入拍数N (含vld首拍)；1=单拍指令，N>1=多拍拼包"},
                {"key": "lat", "title": "输出延迟", "kind": "entry", "width": 16,
                 "tip": "每个输出拍相对包首拍的延迟拍数，多个值用空格隔开，如 '2 5' 表示两个输出拍；0=当拍输出"},
                {"key": "cond", "title": "指令判定条件", "kind": "entry", "width": 40, "weight": 1,
                 "tip": "包首拍判定条件(is_kind_head)，直接写端口名，如 a_vld_i === 1'b1；写回时自动加 beat. 前缀并整体加括号"},
            ],
            title="指令类型表", hint="悬停列名查看填写说明",
            on_add=lambda r: self._on_row_added("指令类型表: 新增一行", r),
            on_remove=lambda r: self.log("指令类型表: 删除一行"),
            on_layout=self._fit,
            unique=lambda s: s.strip(), first_label="指令类型名 ",
        )
        self.t_instr.pack(fill="x", padx=8, pady=6)

        c_stim = make_card(stim)
        c_stim.pack(fill="x", pady=(0, 6))
        self.t_stim = GridTable(
            c_stim,
            [
                {"key": "sig", "title": "信号名", "kind": "combo", "width": 20, "values": lambda: self.in_sigs,
                 "tip": "dut_txn 的输入信号 (下拉选择)"},
                {"key": "typ", "title": "随机类型", "kind": "combo", "width": 10, "values": lambda: P.RANDOM_TYPES,
                 "tip": "fixed: 固定值；dist: 带权重分布；inside: 取值集合/范围；rand: 完全随机(无约束)"},
                {"key": "val", "title": "信号值范围", "kind": "entry", "width": 40, "weight": 1,
                 "tip": "fixed: 任意SV字面量('ha/'d8/'b1/1'b1)；dist: (0:10,1:90) 值:权重；"
                        "inside: (1,2,5,[8:10])；rand: 不可输入"},
            ],
            title="激励配置表",
            on_add=lambda r: self._on_row_added("激励配置表: 新增一行", r),
            on_remove=lambda r: self.log("激励配置表: 删除一行"),
            on_change=self._stim_changed, on_layout=self._fit,
            unique=lambda s: s.strip(), first_label="信号 ",
        )
        self.t_stim.pack(fill="x", padx=8, pady=6)

        c_case = make_card(cases)
        c_case.pack(fill="x", pady=(0, 2))
        self.t_case = GridTable(
            c_case,
            [
                {"key": "name", "title": "用例名", "kind": "entry", "width": 22,
                 "tip": "用例名: 转小写并加 tc_ 前缀作为文件名/类名/注册名"},
                {"key": "kind", "title": "指令类型", "kind": "combo", "width": 16, "values": self._kind_names,
                 "tip": "来自指令类型表第1列；据此推断RM类型(comb/pipe/multicycle)并生成build()"},
                {"key": "custom_btn", "title": "自定义信号", "kind": "button", "width": 14, "data_key": "custom",
                 "tip": "对应 customize_txn：点击弹窗配置该用例固定的输入信号值，关闭窗口自动保存",
                 "text": lambda r: f"自定义信号 ({len(r.extra['custom'])})",
                 "style_fn": lambda r: "Accent.TButton" if r.extra["custom"] else "TButton",
                 "command": self.edit_custom},
                {"key": "rm_btn", "title": "RM判定", "kind": "button", "width": 11,
                 "tip": "编辑RM的 calc_expected/calc_multicycle 整个函数；选择指令类型或已有RM代码时可点击",
                 "text": lambda r: ("RM判定" + sym(" ●", "*")) if r.extra["rm_code"] else "RM判定",
                 "style_fn": lambda r: "Accent.TButton" if r.extra["rm_code"] else "TButton",
                 "enabled": lambda r: bool(
                     r.vars["kind"].get().strip()
                     or (r.extra.get("rm_code") or "").strip()
                     or (r.extra.get("meta") or {}).get("origin") == "external"
                 ),
                 "command": self.edit_rm},
            ],
            title="用例配置表", extras={"custom": [], "rm_code": "", "meta": {}},
            on_add=lambda r: self._on_row_added("用例配置表: 新增一个用例", r),
            on_remove=self._case_removed, confirm_remove=self._confirm_case, on_layout=self._fit,
            unique=lambda s: re.sub("^tc_", "", s.strip().lower()), first_label="用例名 ",
        )
        self.t_case.pack(fill="x", padx=8, pady=6)

    def _build_action_bar(self, parent):
        self._build_cond_card(parent)
        c_bar = make_card(parent, bg=PAL["card_alt"])
        c_bar.pack(fill="x", pady=(0, 6))
        bar = ttk.Frame(c_bar, style="Action.TFrame")
        bar.pack(fill="x", padx=8, pady=6)
        ttk.Button(bar, text=sym("⚡ ") + "生成代码", style="Primary.TButton",
                   command=self.on_generate).pack(side="left", padx=(0, 10))
        tk.Frame(bar, bg="#CBD5E1", width=1, height=22).pack(side="left", padx=(0, 10), fill="y")
        ttk.Button(bar, text="收放日志", command=self.toggle_output).pack(side="left", padx=(0, 6))

        ttk.Label(bar, text="用例", style="Action.TLabel").pack(side="left", padx=(0, 4))
        self.run_case = tk.StringVar()
        self.cb_run = ttk.Combobox(
            bar, textvariable=self.run_case, state="readonly", width=16,
            font="TkFixedFont", postcommand=self._refresh_run_cases,
        )
        self.cb_run.pack(side="left", padx=(0, 10))

        ttk.Label(bar, text="随机种子", style="Action.TLabel").pack(side="left", padx=(0, 4))
        self.seed = tk.StringVar()
        e_seed = ttk.Entry(bar, textvariable=self.seed, width=12, font="TkFixedFont")
        e_seed.pack(side="left", padx=(0, 10))
        ToolTip(e_seed, "整数；留空则使用 Makefile 中的默认 SEED")

        ttk.Label(bar, text="激励笔数", style="Action.TLabel").pack(side="left", padx=(0, 4))
        self.txn_num = tk.StringVar()
        e_txn = ttk.Entry(bar, textvariable=self.txn_num, width=9, font="TkFixedFont")
        e_txn.pack(side="left", padx=(0, 10))
        ToolTip(e_txn, "正整数；对应 Makefile 的 TXN_NUM，留空则使用默认值")

        ttk.Button(bar, text=sym("∿ ") + "查看波形",
                   command=lambda: self.run_make("gui")).pack(side="right")
        for label, target in [("仿真","sim"), ("编译","comp")]:
            ttk.Button(bar,text=label,command=lambda t=target:self.run_make(t)).pack(side="right",padx=2)
        self.btn_run = ttk.Button(bar, text=sym("▶ ") + "编译运行", style="Success.TButton",
                                  command=lambda: self.run_make("all"))
        self.btn_run.pack(side="right", padx=(0, 6))

    # ------------------------------------------------------------ callbacks
    def log(self, msg: str):
        if not self.loading:
            self.outputs.log(msg)

    def _kind_names(self) -> List[str]:
        return [r.vars["name"].get().strip() for r in self.t_instr.rows if r.vars["name"].get().strip()]

    def _case_tc_names(self) -> List[str]:
        out = ["tc_sanity"]
        for r in self.t_case.rows:
            meta = r.extra.get("meta") or {}
            if meta.get("origin") == "external":
                tc = (meta.get("reg_name") or r.vars["name"].get()).strip()
                if tc and tc not in out:
                    out.append(tc)
                continue
            try:
                tc = P.case_names(r.vars["name"].get())[1]
                if tc not in out:
                    out.append(tc)
            except P.PatchError:
                pass
        return out

    def _refresh_run_cases(self):
        self.cb_run.configure(values=self._case_tc_names())

    def _stim_changed(self, row, key):
        if key == "typ":
            w = row.widgets["val"]
            if row.vars["typ"].get() == "rand":
                row.vars["val"].set("")
                w.state(["disabled"])
            else:
                w.state(["!disabled"])

    def _confirm_case(self, row) -> bool:
        name = row.vars["name"].get() or "(未命名)"
        meta = row.extra.get("meta") or {}
        if meta.get("origin") == "external":
            src = meta.get("source_file") or "手写文件"
            open_it = messagebox.askyesno(
                "手写用例不可自动删除",
                f"用例 '{name}' 来自手写文件 {src}。\n"
                "为防止误删同文件中的其他类或手写逻辑，GUI 不会自动删除该文件。\n\n"
                "请手动编辑或删除对应源文件（重新打开 GUI 后将自动同步移除）。\n"
                "是否立即打开该源文件进行编辑？",
                parent=self.root,
            )
            if open_it and meta.get("source_file"):
                self.popups.edit_file(self.out_dir, meta["source_file"], self.log)
            return False
        ok = messagebox.askyesno("确认删除", f"确定删除用例 '{name}' 吗?", parent=self.root)
        if ok:
            self.log(f"用例配置表: 删除用例 '{name}' (点击\"生成代码\"后同步删除其文件)")
        return ok

    def _case_removed(self, row):
        self.popups.destroy_keys([("custom", id(row)), ("rm", id(row))])

    def _row_instr(self, kind: str, quiet: bool = False) -> Optional[Dict[str, Any]]:
        for r in self.t_instr.get_data():
            if r["name"].strip() == kind:
                try:
                    return P.validate_instrs([r])[0]
                except P.PatchError as ex:
                    if not quiet:
                        messagebox.showwarning("指令类型表有误", str(ex), parent=self.root)
                    return None
        return None

    def _edited(self):
        self.t_case.refresh()
        self._fit()

    def edit_custom(self, case_row: Row):
        self.popups.edit_custom(case_row, self.in_sigs, self._edited, self.log, out_dir=self.out_dir)

    def edit_rm(self, case_row: Row):
        kind = case_row.vars["kind"].get().strip()
        meta = case_row.extra.get("meta") or {}
        is_ext = (meta.get("origin") == "external")
        instr = self._row_instr(kind, quiet=is_ext) if kind else None
        if kind and instr is None and not is_ext:
            messagebox.showwarning("无法推断RM", f"指令类型表中找不到有效的指令 '{kind}'", parent=self.root)
            return
        if not kind and not (case_row.extra.get("rm_code") or "").strip() and not is_ext:
            return
        self.popups.edit_rm(case_row, kind, instr, self._edited, self.log, out_dir=self.out_dir)

    def _confirm_shared_rm(self, tc_name: str, rm_cls: str, rm_rel: str, sharers: List[str]) -> bool:
        others = [s for s in sharers if s != tc_name]
        if others:
            who = f"由多个用例共用（{', '.join(sharers)}）"
        else:
            who = "为内置公共 RM 基类"
        return messagebox.askyesno(
            "确认修改共享 RM",
            f"用例 '{tc_name}' 修改的 RM 类 {rm_cls}（位于 {rm_rel}）{who}。\n\n"
            "直接原地回写将同步影响所有使用该 RM 的测试用例。\n"
            "是否确认原地修改该共享 RM？（点击“否”可取消本次写入并手动编辑源文件）",
            parent=self.root,
        )

    # ------------------------------------------------------------ state & run
    def _load(self):
        sync_msgs = S.sync_from_code(self.out_dir, self.cfg)
        g = self.gui
        self.loading = True
        try:
            self.mode.set(g.get("mode","debug"))
            self.in_cond.set(g.get("in_cond", ""))
            self.t_instr.set_data(g.get("instrs", []))
            self.t_stim.set_data(g.get("stim", []))
            self.t_case.set_data(g.get("cases", []))
            run = g.get("run", {})
            self.run_case.set(run.get("case") or "tc_sanity")
            self.seed.set(run.get("seed", ""))
            self.txn_num.set(run.get("txn_num", ""))
        finally:
            self.loading = False
        self.log(f"已加载工程 {self.dut['module']}")
        for m in sync_msgs:
            self.log(m)

    def _collect(self):
        g = self.gui
        g["dark_editor"] = self.popups.dark
        g["mode"] = self.mode.get()
        g["in_cond"] = self.in_cond.get()
        g["instrs"] = self.t_instr.get_data()
        g["stim"] = self.t_stim.get_data()
        g["cases"] = self.t_case.get_data()
        g["run"] = {"case": self.run_case.get(), "seed": self.seed.get(), "txn_num": self.txn_num.get()}

    def save_config(self) -> bool:
        self._collect()
        try:
            C.save(self.out_dir, self.cfg)
            return True
        except OSError as ex:
            self.log(f"保存配置失败: {ex}")
            return False

    def preview(self):
        self.popups.close_all(include_files=False)
        self._collect()
        def show(changes):
            window = tk.Toplevel(self.root)
            window.title("生成差异")
            if not changes:
                ttk.Label(window,text="无变化",padding=24).pack()
                return
            pick = ttk.Combobox(window,values=list(changes),state="readonly")
            pick.pack(fill="x",pady=6)
            box = tk.Text(window,width=110,height=35,wrap="none",font="TkFixedFont")
            for side, orient, view in [("right","vertical",box.yview),("bottom","horizontal",box.xview)]:
                bar = ttk.Scrollbar(window,orient=orient,command=view)
                bar.pack(side=side,fill="y" if side=="right" else "x")
                box.configure(**{("y" if side=="right" else "x")+"scrollcommand":bar.set})
            box.pack(fill="both",expand=True)
            for tag,color in [("+","#D1FAE5"),("-","#FFE4E6"),("@","#DBEAFE")]:
                box.tag_configure(tag,background=color)
            def render(*_):
                key = list(changes)[pick.current()]
                path = self.out_dir/key
                old = path.read_text(encoding="utf8") if path.is_file() else ""
                box.configure(state="normal")
                box.delete("1.0","end")
                for line in difflib.unified_diff(old.splitlines(),(changes[key] or "").splitlines(),lineterm=""):
                    box.insert("end",line+"\\n",line[:1] if line.startswith(("+","-","@")) else ())
                box.configure(state="disabled")
            pick.bind("<<ComboboxSelected>>",render)
            pick.current(0)
            render()
        try:
            P.apply_all(self.out_dir,copy.deepcopy(self.cfg),lambda *_: True,preview=show)
        except (P.PatchError,OSError,ValueError) as ex:
            messagebox.showerror("预览失败",str(ex),parent=self.root)

    def on_generate(self):
        self.popups.close_all()
        self._collect()
        self.log("开始生成代码...")
        try:
            msgs = P.apply_all(self.out_dir, self.cfg, confirm_shared_rm=self._confirm_shared_rm)
        except (P.PatchError, OSError, ValueError) as ex:
            self.log(f"生成失败: {ex}")
            messagebox.showerror("生成代码失败", str(ex), parent=self.root)
            return
        # Sync updated external metadata snapshots & propagated shared RM code back to live table rows
        for row, c in zip(self.t_case.rows, self.gui.get("cases", [])):
            row.extra["meta"] = copy.deepcopy(c.get("meta") or {})
            row.extra["rm_code"] = c.get("rm_code", "")
        self.t_case.refresh()
        for m in msgs:
            self.log(m)
        S.update_snapshot(self.out_dir, self.cfg)
        self.save_config()
        self.history.clear()
        self.check()
        self.log("生成代码完成, 配置已保存")

    def run_make(self, target: str):
        self.runner.start(self.out_dir, target, self.run_case.get(), self.seed.get(), self.txn_num.get(), self.mode.get())

    def on_close(self):
        if self.root.state() == "normal":
            self.gui["window"] = [self.root.winfo_width(), self.root.winfo_height()]
        self.popups.close_all()
        self.save_config()
        self.runner.stop()
        self.root.destroy()


def launch(out_dir, dut_info=None) -> int:
    out = pathlib.Path(out_dir).resolve()
    if not out.is_dir():
        print(f"[ERROR] UT directory does not exist: '{out_dir}'", file=sys.stderr)
        return 1
    try:
        cfg = C.load(out)
    except (OSError, ValueError) as ex:
        print(f"[ERROR] Failed to read {C.CONFIG_NAME} in '{out}': {ex}", file=sys.stderr)
        return 1
    if dut_info is not None:
        cfg = cfg or {"gui": C.default_gui_cfg()}
        cfg["dut"] = C.dut_to_dict(dut_info)
    if not cfg or "dut" not in cfg:
        print(f"[ERROR] No DUT metadata in '{out}'. Generate with python gen_sv_ut.py -f <dut> --gui.",
              file=sys.stderr)
        return 1
    try:
        root = tk.Tk()
    except tk.TclError as ex:
        print(f"[ERROR] Cannot open display for tkinter: {ex}", file=sys.stderr)
        return 1
    setup_fonts(root)
    App(root, out, cfg)
    root.mainloop()
    return 0
