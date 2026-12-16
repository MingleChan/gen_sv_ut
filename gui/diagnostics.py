"""Read the generated scoreboard format. Keep the original simulator output."""
import re
import tkinter as tk
from tkinter import ttk
from .workbench import table


def difference(expected,actual):
    if not all(re.fullmatch(r'0x[0-9a-f]+',x,re.I) for x in (expected,actual)):
        return "未知或非数值"
    mask=int(expected,16)^int(actual,16)
    indices=[]
    bits=mask
    while bits and len(indices)<32:
        indices.append(str((bits & -bits).bit_length()-1))
        bits &= bits-1
    return f"0x{mask:X}   [{','.join(indices)}{'…' if bits else ''}]"


def issues(lines):
    header=""
    inputs=""
    for line in lines:
        if m:=re.search(r"\[SCB MISMATCH\]\[ch=(.*?)\] RM txn_id=(\d+)",line):
            header=f"{m[1]}  #{m[2]}"
            inputs=""
        elif "Trigger Input Snapshot" in line:
            inputs=line.partition(":")[2].strip()
        elif m:=re.search(r"\[DIFF\]\s+(.+?)\s*\|\s*EXP:\s*(.*?)\s*\|\s*ACT:\s*(.*)",line):
            x,y=m[2],m[3].strip()
            yield (header,m[1],x,y,difference(x,y),inputs)
        elif re.search(r"\b(error|fatal|warning|timeout|fail)\b",line,re.I):
            m=re.search(r'([^\s"(),]+?\.(?:svh?|vh?))\s*(?::|\(|,)\s*(\d+)',line,re.I)
            yield ("诊断",m[1] if m else "",m[2] if m else "","","",line.strip())


class Diagnostics:
    def __init__(self,a,page):
        self.app=a
        self.lines=[]
        self.last=[]
        self.cmd=""
        bar=ttk.Frame(page)
        bar.pack(fill='x',pady=5)
        self.only=tk.BooleanVar()
        ttk.Checkbutton(bar,text="仅比对差异",variable=self.only,command=self.display).pack(side="left")
        for title,fn in [("复制选中项",self.copy),("复制命令",self.command),("查看波形",lambda:a.run_make("gui")),
                         ("打开默认 RM",lambda:a.popups.edit_file(a.out_dir,'tb/env/dut_rm.sv',a.log))]:
            ttk.Button(bar,text=title,command=fn).pack(side="left",padx=2)
        self.detail=ttk.Label(page,text="双击文件诊断跳转到源代码。保留原始终端输出。",wraplength=800)
        self.detail.pack(side='bottom',fill='x',pady=6)
        self.tree=table(page,{"通道 / 事务":128,"字段 / 文件":160,"期望 / 行号":110,"实际":92,"异或 / 位号":160,"输入 / 消息":260})
        self.tree.bind("<<TreeviewSelect>>",self.selected)
        self.tree.bind("<Double-1>",self.jump)

    def selected(self,*_):
        if key:=self.tree.focus():
            self.detail.configure(text=self.tree.set(key,"输入 / 消息")[:600])

    def jump(self,_):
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
            self.cmd=chunk.strip()[2:]
            self.last=[]
            self.display()
        for line in chunk.splitlines():
            if self.app.reg_total and re.search(r'SEED=\d+\s*:\s*(PASS|FAIL|UNCHECKED|TIMEOUT|ERROR)',line):
                self.app.reg_count+=1
                self.app.progress.configure(value=self.app.reg_count,maximum=self.app.reg_total)
            if re.search(r"SCB MISMATCH|Trigger Input Snapshot|\[DIFF\]|\b(error|fatal|warning|timeout|fail)\b",line,re.I):
                if len(self.lines)<4000:
                    self.lines.append(line)
            if "[TB_TOP] SIMULATION PASS" in line:
                self.app.passed=True
            if "BYPASS_SCB UNCHECKED" in line or "SIMULATION FAIL" in line:
                self.app.unchecked=True
        if chunk.startswith("[make "):
            self.last=list(issues(self.lines))
            self.display()
        self.app.outputs.append_term(chunk)

    def display(self):
        self.tree.delete(*self.tree.get_children())
        for row in self.last:
            if not self.only.get() or row[0]!="诊断":
                self.tree.insert('', 'end',values=row)
        self.app.nav[6].configure(text=f"问题定位    {len(self.last)}")
