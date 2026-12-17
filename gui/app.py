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
from .theme import PAL, make_card, reinforce_style_fonts, setup_fonts
from .widgets import GridTable, Row


class App:
    def __init__(self, root: tk.Tk, out_dir: pathlib.Path, cfg: Dict[str, Any]):
        self.root, self.out_dir, self.cfg = root, out_dir, cfg
        self.dut, self.gui = cfg["dut"], cfg["gui"]
        self.in_sigs, self.all_sigs = P.signal_names(self.dut)
        self.loading = False
        self.history, self.future = [], []
        self.pending = None
        self.popups = PopupManager(root)
        self.popups.dark = self.gui.get("dark_editor",False)
        self.popups.rtl = self.dut.get("dut_file","")
        self.popups.params = [p["name"] for p in self.dut.get("params", [])]
        self.popups.inputs = self.in_sigs
        self.popups.outputs = [p["name"] for p in self.dut["ports"] if p["direction"] != "input"]
        root.title(f"gen_sv_ut GUI - {self.dut['module']}")
        root.minsize(900, 570)
        self._build()
        self.runner = MakeRunner(
            root,
            log_fn=self.log,
            term_fn=self.issues.feed,
            on_busy=self._busy,
        )
        self._load()
        self._refresh_run_cases()
        self.saved = self.snapshot()
        if self.gui.get("draft"):
            self.run_state="草稿已保存，待生成"
        reinforce_style_fonts(root)
        w,h = self.gui.get("window", (1200,800))
        root.geometry(f"{min(w,root.winfo_screenwidth()-40)}x{min(h,root.winfo_screenheight()-75)}+20+20")
        self.tables = [self.t_instr,self.t_stim,self.t_case]
        for table in self.tables:
            table.bind("<<RowsChanged>>",self._fit)
        self.in_cond.trace_add("write",self._fit)
        for key, action in [("<Control-s>",self.save_config), ("<Control-g>",self.on_generate),
                            ("<Control-z>",self.undo), ("<Control-y>",lambda:self.undo(True)),
                            ("<F5>",lambda:self.run_make("all")), ("<F6>",lambda:self.run_make("comp")),
                            ("<F7>",lambda:self.run_make("sim")), ("<Shift-F5>",self.cancel)]:
            root.bind(key,lambda e,fn=action:fn())
        self.check()
        from .live import LiveSync
        self.live = LiveSync(self)
        root.bind("<Destroy>", self._destroy, add="+")
        root.protocol("WM_DELETE_WINDOW", self.on_close)
        # Older configs may have saved a collapsed workspace or a stale tab.
        self.gui.pop("split", None)
        self.gui.pop("page", None)

    @staticmethod
    def _param_val(p) -> str:
        t = p.get("text", "")
        return t.split("=", 1)[1].strip() if "=" in t else ""

    @staticmethod
    def _port_width(p) -> str:
        dims = re.findall(r"\[[^\]]*\]", p.get("text", ""))
        return " ".join(dims) if dims else "1"

    def fit_output(self):
        height = self.v_pane.winfo_height()
        if height > 1:
            bottom = min(self.bottom.winfo_reqheight(), max(155, int(height * .28)), 210)
            self.v_pane.sashpos(0, max(0, height - bottom))

    def toggle_output(self):
        if self.outputs.winfo_manager():
            self.outputs.pack_forget()
            self.bottom.update_idletasks()
            self.v_pane.sashpos(0, self.v_pane.winfo_height()-self.bottom.winfo_reqheight())
        else:
            self.outputs.pack(fill="both",expand=True)
            self.bottom.update_idletasks()
            self.fit_output()

    def sources(self):
        # Reuse a simulation binary only for a known build in this session.
        from hashlib import sha256
        h=sha256(self.mode.get().encode())
        try:
            sim=self.out_dir/"sim"
            sources=[sim/"Makefile",self.out_dir/"rtl/rtl.f",self.out_dir/"tb/tb.f"]
            makefile=sources[0].read_text(encoding='utf8')
            # Custom build rules may have dependencies not in the two file lists.
            import json
            from core.output import STATE, digest
            generated=json.loads((self.out_dir/STATE).read_text(encoding="utf8"))
            if generated.get("files",{}).get("sim/Makefile")!=digest(makefile):
                return None
            if re.search(r"(?m)^(?:DPI_SRCS|INC_DIRS)\s*[:+?]?=[ \t]*\S",makefile):
                return None
            if not all(re.search(r"(?m)^"+name+r"\s*:=\s*"+re.escape(value)+r"\s*$",makefile)
                       for name,value in (("RTL_FILELIST","../rtl/rtl.f"),("TB_FILELIST","../tb/tb.f"))):
                return None
            roots=[sim]
            for listing in sources[1:]:
                for line in listing.read_text(encoding="utf8").splitlines():
                    item=line.strip()
                    if not item or item.startswith(("//","+define+")):
                        continue
                    if item.startswith("+incdir+"):
                        roots.extend(sim/f for f in item[8:].split("+"))
                    elif item.startswith(("+","-")) or "$" in item:
                        return None
                    else:
                        sources.append(sim/item.strip('"'))
            seen=set()
            for f in sources:
                f=f.resolve()
                if f in seen:
                    continue
                seen.add(f)
                data=f.read_bytes()
                h.update(str(f).encode()+b'\0'+sha256(data).digest())
                for text in re.findall(r'\x60include\s+([^\n]+)',P._mask_sv_comments(data.decode())):
                    m=re.match(r'"([^"]+)"',text)
                    if not m:
                        return None
                    paths={(d/m[1]).resolve() for d in [f.parent,*roots] if (d/m[1]).is_file()}
                    if len(paths)!=1:
                        return None
                    sources.extend(paths)
            return h.digest()
        except (OSError,ValueError):
            return None

    def current_build(self,signature=None):
        return bool(getattr(self,"built",None) and self.built==(signature or self.sources())
                    and self.binary_stamp()==self.binary and self.binary)

    def binary_stamp(self):
        try:
            f=(self.out_dir/'sim/uvsim').stat()
            return f.st_size,f.st_mtime_ns
        except OSError:
            return None

    def prepare(self):
        if self.runner.proc:
            return False
        self.popups.close_all()
        if self.snapshot()!=self.saved or self.gui.get("draft"):
            if not self.on_generate():
                return False
        self.before_build = self.sources()
        return True

    def cancel(self):
        self.retries.clear()
        self.runner.cancel()

    def next_retry(self):
        if self.retries and not self.runner.proc:
            tc,seed=self.retries.pop(0)
            self.run_case.set(tc)
            self.seed.set(seed)
            self.mode.set("debug")
            self.before_build=self.sources()
            self.runner.start(self.out_dir,"all",tc,seed,self.txn_num.get(),"debug")

    def _busy(self, busy):
        self.btn_run.state(["disabled"] if busy else ["!disabled"])
        target=self.runner.target
        if busy:
            self.passed=self.unchecked=False
            self.run_state=f"执行中   {target}"
            if target in ("all","comp","regress"):
                self.built=None
        else:
            if target=="regress":
                self.reg_total=0
            self.refresh_results()
            self.t_case.refresh()
            if self.retries:
                self.root.after_idle(self.next_retry)
            if self.runner.rc:
                self.run_state=f"{target} 失败   ({self.runner.rc})"
            elif target in ("sim","all"):
                self.run_state="仿真通过" if self.passed and not self.unchecked else "结束，未确认通过"
            else:
                self.run_state=f"{target} 完成"
            if not self.runner.rc and target in ("all","comp"):
                self.built=getattr(self,"before_build",None)
                self.binary=self.binary_stamp()
        self.state.configure(text=self.run_state if self.saved==self.snapshot() else "有未保存修改")

    def _fit(self, *_):
        if not self.loading and hasattr(self,"tables"):
            if self.pending:
                self.root.after_cancel(self.pending)
            self.pending = self.root.after(250,self.check)

    def snapshot(self):
        return [self.in_cond.get(), *(table.get_data() for table in (self.t_instr,self.t_stim,self.t_case))]

    def check(self):
        if self.pending:
            self.root.after_cancel(self.pending)
            self.pending = None
        state = self.snapshot()
        if self.history:
            # Reuse untouched rows across undo snapshots, especially long hand-written RMs.
            for group in range(1,4):
                old=self.history[-1][group]
                for i,(before,after) in enumerate(zip(old,state[group])):
                    if before==after:
                        state[group][i]=before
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
        self.timeline.specs = P.validate_instrs(instrs) if text else []
        self.timeline.draw()
        if instrs!=getattr(self,"previous_instrs",None):
            self.previous_instrs=instrs
            self.t_case.refresh()
        self.stim_detail()
        self.case_detail()
        self.update_overview(state,note)
        self.diagnostics = note
        self.status.configure(text=f"{len(instrs)} 指令    {len(stim)} 激励    {len(cases)} 用例     "
                              + ((f"{len(note)} 条提示（点击查看）   "+note[0]) if note else "Ctrl+D 复制行     Ctrl+Z / Y 撤销 / 重做     Ctrl+S 保存     F5 编译运行"),
                              foreground=("#FFC879" if self.gui.get("dark") else "#B45309") if note else PAL["muted"])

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

    def _build(self):
        from .desk import build
        build(self)

    def last_result(self,row):
        meta=row.extra.get("meta") or {}
        try:
            tc=meta.get("reg_name") or P.case_names(row.vars["name"].get())[1]
        except P.PatchError:
            return "—"
        results=[s for k,s in self.gui.get("last_regression",{}).items() if k.startswith(tc+"/")]
        return next((s for s in results if s!="PASS"),"PASS" if results else "未运行")

    def model_label(self,kind,meta=None):
        if meta and meta.get("origin") == "external":
            if meta.get("multi_rm"):
                return "多个 RM"
            if meta.get("rm_base"):
                return meta["rm_base"].upper() + (f"  /  {meta['rm_param']}" if meta.get("rm_param") else "")
        r = self._row_instr(kind,quiet=True)
        return (P.infer_rm(r)[0].upper()+"  /  "+", ".join(map(str,r["lat"]))) if r else "—"

    @staticmethod
    def rm_status(row):
        meta = row.extra.get("meta") or {}
        if meta.get("multi_rm"):
            return "多个 RM"
        if meta.get("origin") == "external" and not meta.get("rm_file"):
            return "待核对"
        if row.extra.get("rm_code"):
            return "共享 RM" if meta.get("rm_shared") else "已编辑"
        return "待填写"

    def _build_tables(self, parent, stim, cases):
        c_instr = make_card(parent)
        c_instr.pack(fill="both", expand=True, pady=(0, 6))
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
        self.t_instr.pack(fill="both", expand=True, padx=8, pady=6)

        c_stim = make_card(stim)
        c_stim.pack(fill="both", expand=True, pady=(0, 6))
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
        self.t_stim.pack(fill="both", expand=True, padx=8, pady=6)

        c_case = make_card(cases)
        c_case.pack(fill="both", expand=True, pady=(0, 2))
        self.t_case = GridTable(
            c_case,
            [
                {"key": "name", "title": "用例名", "kind": "entry", "width": 22,
                 "tip": "用例名: 转小写并加 tc_ 前缀作为文件名/类名/注册名"},
                {"key": "kind", "title": "指令类型", "kind": "combo", "width": 16, "values": self._kind_names,
                 "tip": "来自指令类型表第1列；据此推断RM类型(comb/pipe/multicycle)并生成build()"},
                {"key":"model","title":"模型 / 输出拍","kind":"label","width":16,
                 "text":lambda r:self.model_label(r.vars["kind"].get(), r.extra.get("meta"))},
                {"key":"result","title":"最近回归","kind":"label","width":12,
                 "text":lambda r:self.last_result(r)},
                {"key": "custom_btn", "title": "自定义信号", "kind": "button", "width": 14, "data_key": "custom",
                 "tip": "对应 customize_txn：点击弹窗配置该用例固定的输入信号值，关闭窗口自动保存",
                 "text": lambda r: f"自定义信号 ({len(r.extra['custom'])})",
                 "style_fn": lambda r: "Accent.TButton" if r.extra["custom"] else "TButton",
                 "command": self.edit_custom},
                {"key": "rm_btn", "title": "RM判定", "kind": "button", "width": 11,
                 "tip": "编辑RM的 calc_expected/calc_multicycle 整个函数；选择指令类型或已有RM代码时可点击",
                 "text": self.rm_status,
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
        self.t_case.pack(fill="both", expand=True, padx=8, pady=6)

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

    def _stim_changed(self,row,key):
        if key == "typ" and row.vars["typ"].get()=="rand":
            row.vars["val"].set("")

    def _confirm_case(self, row) -> bool:
        name = row.vars["name"].get() or "(未命名)"
        meta = row.extra.get("meta") or {}
        if meta.get("origin") == "external":
            src = meta.get("source_file") or "手写文件"
            open_it = messagebox.askyesno(
                "手写用例不可自动删除",
                f"用例 '{name}' 来自手写文件 {src}。\n"
                "为防止误删同文件中的其他类或手写逻辑，GUI 不会自动删除该文件。\n\n"
                "请手动编辑或删除对应源文件（关闭编辑窗口后自动同步）。\n"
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
        if is_ext and (meta.get("multi_rm") or not meta.get("rm_file")):
            self.log("无法唯一确定 RM 实现，请在源文件中核对绑定")
            return self.popups.edit_file(self.out_dir, meta["source_file"], self.log)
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
        if self.gui.get("draft") and self.cfg.get("file_hashes"):
            # Keep saved drafts intact until the background conflict check.
            sync_msgs = []
        else:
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
        if self.snapshot()!=self.saved:
            self.gui["draft"]=True
            self.run_state="草稿已保存，待生成"
        try:
            C.save(self.out_dir, self.cfg)
            self.saved = self.snapshot()
            for table in self.tables:
                table.clear_marks()
            self.check()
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
        if self.runner.proc is not None:
            self.log("任务运行中，暂停生成")
            return False
        self.popups.close_all()
        self._collect()
        if self.cfg.get("file_hashes"):
            _,_,changed,deleted,_ = S._detect_disk_changes(self.out_dir,self.cfg['file_hashes'],self.cfg.get('file_stats',{}))
            if changed or deleted:
                messagebox.showwarning("检测到外部修改","请点击“同步代码”核对磁盘修改后再生成。\n"+"\n".join(sorted(changed | deleted)),parent=self.root)
                return False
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
        self.live.notify("")
        self.gui.pop("draft",None)
        self.built=None
        self.run_state="已生成"
        self.saved=self.snapshot()
        if not self.save_config():
            return False
        self.history.clear()
        self.future.clear()
        self.check()
        self.log("生成代码完成")
        return True

    def run_make(self, target: str):
        if target in ("all","comp","sim"):
            if not self.prepare():
                return
            if target=="all" and self.current_build(self.before_build):
                self.log("当前会话的编译输入和可执行文件未变，直接仿真")
                target="sim"
            elif target=="sim" and not self.current_build(self.before_build):
                self.log("无法确认已有编译产物与当前工程一致，将先编译")
                target="all"
        self.runner.start(self.out_dir,target,self.run_case.get() if target in ("sim","all","gui") else "",
                          self.seed.get() if target in ("sim","all","gui") else "",self.txn_num.get(),self.mode.get())

    def _destroy(self, event):
        if event.widget is self.root:
            if self.pending:
                self.root.after_cancel(self.pending)
            self.live.close()

    def on_close(self):
        if self.root.state() == "normal":
            self.gui["window"] = [self.root.winfo_width(), self.root.winfo_height()]
        self.popups.close_all()
        if not self.save_config():
            if not messagebox.askyesno("保存失败","关闭并放弃未保存的草稿？",parent=self.root):
                return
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
        from .launcher import desktop
        root = desktop()
    except tk.TclError as ex:
        print(f"[ERROR] Cannot open display for tkinter: {ex}", file=sys.stderr)
        return 1
    setup_fonts(root)
    App(root, out, cfg)
    root.mainloop()
    return 0
