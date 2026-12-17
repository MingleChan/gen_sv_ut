"""Read the generated scoreboard format. Keep the original simulator output."""
import re
import tkinter as tk
from tkinter import ttk
from .workbench import table


def issues(lines):
    header=""
    inputs=""
    for index, line in enumerate(lines):
        if m:=re.search(r"\[SCB MISMATCH\]\[ch=(.*?)\] RM txn_id=(\d+)",line):
            header=f"{m[1]}  #{m[2]}"
            inputs=""
        elif "Trigger Input Snapshot" in line:
            inputs=line.partition(":")[2].strip()
        elif m:=re.search(r"\[DIFF\]\s+(.+?)\s*\|\s*EXP:\s*(.*?)\s*\|\s*ACT:\s*(.*)",line):
            x,y=m[2],m[3].strip()
            yield (header,m[1],x,y,inputs,index)
        elif re.search(r"\b(error|fatal|warning|timeout|fail)\b",line,re.I):
            m=re.search(r'([^\s"(),]+?\.(?:svh?|vh?))\s*(?::|\(|,)\s*(\d+)',line,re.I)
            yield ("诊断",m[1] if m else "",m[2] if m else "","",line.strip(),index)


class Diagnostics:
    def __init__(self,a,page):
        self.app=a
        self.lines=[]
        self.positions=[]
        self.file_log=None
        self.log_box=None
        self.last=[]
        self.cmd=""
        bar=ttk.Frame(page)
        bar.pack(fill='x',pady=5)
        self.only=tk.BooleanVar()
        ttk.Checkbutton(bar,text="仅比对差异",variable=self.only,command=self.display).pack(side="left")
        for title,fn in [("打开源码",self.source),("复制选中项",self.copy),("复制命令",self.command),("查看波形",lambda:a.run_make("gui")),
                         ("打开默认 RM",lambda:a.popups.edit_file(a.out_dir,'tb/env/dut_rm.sv',a.log))]:
            ttk.Button(bar,text=title,command=fn).pack(side="left",padx=2)
        self.detail=ttk.Label(page,text="双击问题定位到日志。选中文件诊断后点击“打开源码”查看对应行。",wraplength=800)
        self.detail.pack(side='bottom',fill='x',pady=6)
        self.tree=table(page,{"通道 / 事务":128,"字段 / 文件":160,"期望 / 行号":110,"实际":92,"输入 / 消息":420})
        self.tree.bind("<<TreeviewSelect>>",self.selected)
        self.tree.bind("<Double-1>",self.jump)

    def selected(self,*_):
        if key:=self.tree.focus():
            self.detail.configure(text=self.tree.set(key,"输入 / 消息")[:600])

    def load_log(self, path):
        with path.open("rb") as stream:
            stream.seek(max(0, path.stat().st_size - 500000))
            text = stream.read().decode("utf8", "replace").replace("\r\n", "\n")
        self.file_log = (path.name, text)
        self.last = list(issues(text.split("\n")))
        self.display()
        self.log_box = self.viewer(path.name, text)

    def viewer(self, title, text, line=None):
        from .theme import PAL
        from .dialogs import place_dialog
        win = tk.Toplevel(self.app.root)
        win.withdraw()
        win.title(title)
        box = tk.Text(win, bg=PAL["term_bg"], fg=PAL["term_fg"], font="TkFixedFont", width=105)
        bar = ttk.Scrollbar(win, command=box.yview)
        bar.pack(side="right", fill="y")
        box.configure(yscrollcommand=bar.set)
        box.pack(fill="both", expand=True)
        box.insert("1.0", text)
        box.configure(state="disabled")
        place_dialog(win, self.app.root)
        if line is None:
            box.see("end")
        else:
            self.highlight(box, line)
        return box

    @staticmethod
    def highlight(box, line):
        pos = f"{line}.0"
        box.tag_configure("issue", background="#FFE597", foreground="#172033")
        box.tag_remove("issue", "1.0", "end")
        box.tag_add("issue", pos, f"{line}.end")
        box.tag_raise("issue")
        box.after_idle(lambda: box.see(pos))

    def jump(self, event=None):
        key = self.tree.identify_row(event.y) if event else self.tree.focus()
        if not key:
            return
        index = self.last[int(key)][-1]
        if self.file_log:
            if self.log_box is None or not self.log_box.winfo_exists():
                self.log_box = self.viewer(*self.file_log, index + 1)
            else:
                win = self.log_box.winfo_toplevel()
                win.deiconify()
                win.lift()
                self.highlight(self.log_box, index + 1)
            return
        a = self.app
        out = a.outputs
        line = self.positions[index] - out.term_offset
        if line <= 0:
            self.viewer("原始终端已截断或清空 · 诊断摘录", "\n".join(self.lines), index + 1)
            return
        if not out.winfo_manager():
            a.toggle_output()
        if not out.run_panel.winfo_manager():
            out.select_view("终端")
        if out.winfo_height() < 60:
            a.fit_output()
        self.highlight(out.run_text, line)

    def source(self):
        if not (key:=self.tree.focus()):
            return
        row=self.tree.item(key,"values")
        if row[0]!="诊断" or not row[1]:
            return
        p=(self.app.out_dir/'sim'/row[1]).resolve()
        if p.is_file():
            self.app.popups.show_source(p,int(row[2]))

    def command(self):
        if self.cmd:
            self.tree.clipboard_clear()
            self.tree.clipboard_append(self.cmd)

    def copy(self):
        text="\n".join("\t".join(self.tree.item(k,"values")) for k in self.tree.selection())
        if text:
            self.tree.clipboard_clear()
            self.tree.clipboard_append(text)

    def feed(self,chunk):
        if chunk.startswith("\n$ "):
            self.lines.clear()
            self.positions.clear()
            self.file_log=None
            self.cmd=chunk.strip()[2:]
            self.last=[]
            self.display()
        out = self.app.outputs
        start = out.term_offset + int(out.run_text.index("end-1c").split(".")[0])
        for number, line in enumerate(chunk.splitlines(), start):
            if self.app.reg_total and re.search(r'SEED=\d+\s*:\s*(PASS|FAIL|UNCHECKED|TIMEOUT|ERROR)',line):
                self.app.reg_count+=1
                self.app.progress.configure(value=self.app.reg_count,maximum=self.app.reg_total)
            if re.search(r"SCB MISMATCH|Trigger Input Snapshot|\[DIFF\]|\b(error|fatal|warning|timeout|fail)\b",line,re.I):
                if len(self.lines)<4000:
                    self.lines.append(line)
                    self.positions.append(number)
            if "[TB_TOP] SIMULATION PASS" in line:
                self.app.passed=True
            if "BYPASS_SCB UNCHECKED" in line or "SIMULATION FAIL" in line:
                self.app.unchecked=True
        if chunk.startswith("[make "):
            self.file_log=None
            self.last=list(issues(self.lines))
            self.display()
        self.app.outputs.append_term(chunk)

    def display(self):
        self.tree.delete(*self.tree.get_children())
        for i, row in enumerate(self.last):
            if not self.only.get() or row[0]!="诊断":
                self.tree.insert('', 'end', iid=str(i), values=row[:-1])
        self.app.nav[6].configure(text=f"问题定位    {len(self.last)}")
