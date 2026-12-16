"""Conservative conflict checks and a fixed-cycle schedule viewer."""
import re
import tkinter as tk
from tkinter import ttk
from . import patcher as P
from .theme import PAL


def facts(expr):
    # Only infer necessary conditions of simple conjunctions. Never strip an OR.
    if re.search(r"\||\?|/\*|//",expr):
        return {}
    result = {}
    for part in expr.split("&&"):
        m = re.fullmatch(r"\s*(!?)\s*(?:beat\.)?([a-zA-Z_]\w*)(?:\s*===?\s*(\d+)(?:'([bhd])([0-9a-f]+))?)?\s*",part,re.I)
        if not m:
            continue
        neg, key, value, radix, digits = m.groups()
        if neg and value:
            continue
        if radix:
            try:
                v = int(digits,dict(b=2,h=16,d=10)[radix.lower()])
                if v.bit_length()>int(value):
                    continue
            except ValueError:
                continue
        else:
            v = int(value) if value else (0 if neg else 'nonzero')
        result[key] = v
    return result


def exclusive(a,b):
    for k in a.keys() & b.keys():
        x,y = a[k],b[k]
        if x!=y and ('nonzero' not in (x,y) or 0 in (x,y)):
            return True
    return False


def timing(rows):
    specs = P.validate_instrs(rows)
    constraints = {r['name']:facts(r['cond']) for r in specs}
    at,notes,lines = {},[],[]
    for r in specs:
        for t in r['lat']:
            at.setdefault(t,set()).add(r['name'])
    for r in specs:
        name,beats,out = r['name'],r['beats'],r['lat']
        if min(out)<beats-1:
            notes.append(f"{name} 输出早于输入收齐")
        peers = {other for t in out for other in at[t] if other>name and
                 not exclusive(constraints[name],constraints[other])}
        if peers:
            notes.append(f"{name} 与 {'/'.join(sorted(peers))} 若同时启动，可能同拍输出")
        prior = {k for t in out for k in at.get(t+1,())}
        if prior:
            notes.append(f"{'/'.join(sorted(prior))} 后一拍发 {name} 可能同拍输出")
        lines.append(name+"  "+" ".join(map(str,out)))
    return "\n".join(lines),notes


class Wave(ttk.Frame):
    def __init__(self,parent):
        super().__init__(parent,style='Card.TFrame',padding=8)
        self.specs = []
        self.step = 68
        bar = ttk.Frame(self,style='Card.TFrame')
        bar.pack(fill='x')
        ttk.Label(bar,text="预计时序",style="CardTitle.TLabel").pack(side="left")
        self.offset = tk.StringVar(value="1")
        for label,step in [("+",12),("−",-12)]:
            ttk.Button(bar,text=label,width=3,command=lambda d=step:self.zoom(d)).pack(side="right")
        ttk.Spinbox(bar,width=4,from_=0,to=999,textvariable=self.offset).pack(side="right",padx=5)
        ttk.Label(bar,text="相邻指令启动间隔（拍）",style="CardMuted.TLabel").pack(side="right")
        self.info = ttk.Label(bar,style="CardMuted.TLabel",width=1)
        self.info.pack(side="left",padx=10,fill='x',expand=True)
        self.canvas = c = tk.Canvas(self,highlightthickness=0,height=175)
        self.scroll = scroll = ttk.Scrollbar(self,orient='horizontal',command=c.xview)
        c.configure(xscrollcommand=scroll.set)
        c.pack(fill='x',pady=(6,0))
        scroll.pack(fill='x')
        self.offset.trace_add("write",self.draw)
        c.bind("<Control-MouseWheel>",lambda e:self.zoom(10 if e.delta>0 else -10))
        c.bind("<ButtonPress-1>",lambda e:c.scan_mark(e.x,e.y))
        c.bind("<B1-Motion>",lambda e:c.scan_dragto(e.x,e.y,gain=1))
        c.bind("<Motion>",self.inspect)

    def zoom(self,d):
        self.step = max(32,min(155,self.step+d))
        self.draw()

    def inspect(self,e):
        tick = int((self.canvas.canvasx(e.x)-126)//self.step)
        found = self.events.get(tick,[])
        self.info.configure(text=f"T+{tick}   "+'   '.join(found) if tick>=0 else "")

    def draw(self,*_):
        c = self.canvas
        c.delete('all')
        self.events = {}
        self.info.configure(text="蓝色输入    青色输出    拖动查看后续拍")
        gap = self.offset.get()
        gap = min(int(gap),999) if gap.isascii() and gap.isdigit() and len(gap)<=4 else 0
        height = max(140,66+len(self.specs)*42)
        c.configure(bg=PAL["card_alt"],height=height)
        last = max([16]+[i*gap+max(*r['lat'],r['beats'])+2 for i,r in enumerate(self.specs)])
        s = self.step
        # Draw only the visible ticks even for very large configured delays.
        if last>1000000:
            self.info.configure(text="仅预览前 1,000,000 拍")
        width = 126+min(last,1000000)*s
        c.configure(scrollregion=(0,0,width,height))
        for i,r in enumerate(self.specs):
            y = 61+i*42
            start = i*gap
            name = r['name']
            c.create_text(12,y+15,text=name[:12],anchor='w',fill=PAL['title'],font="TkFixedFont")
            c.create_line(126,y+16,width,y+16,fill=PAL['border'])
            x = 126+s*start
            c.create_rectangle(x+2,y-3,x+min(max(1,r['beats']),1000000)*s-2,y+15,fill=PAL['primary'],outline='')
            c.create_text(x+s/2,y+7,text='IN' if r['beats'] else 'RM',fill='white')
            self.events.setdefault(start,[]).append(name+" 输入")
            for delay in set(r['lat']):
                tick = start+delay
                count = r['lat'].count(delay)
                if tick>1000000:
                    continue
                x = 126+tick*s
                c.create_rectangle(x+2,y+17,x+s-2,y+35,fill=PAL['success'],outline='')
                c.create_text(x+s/2,y+26,text='OUT' if count==1 else f"×{count}",fill='white')
                self.events.setdefault(tick,[]).append(name+" 输出")
        c.create_text(12,39,text="CLK",anchor='w',fill=PAL['muted'])
        def scale(lo,hi):
            self.scroll.set(lo,hi)
            c.delete('ticks')
            for t in range(max(0,int(c.canvasx(0)//s)-6),min(last,int(c.canvasx(c.winfo_width())//s)+2)):
                x = 126+t*s
                c.create_line(x,0,x,height,fill=PAL['border'],dash=(2,4),tags='ticks')
                c.create_text(x+s/2,13,text=t,fill=PAL['muted'],tags='ticks')
                c.create_line(x,49,x,32,x+s/2,32,x+s/2,49,x+s,49,fill=PAL['muted'],tags='ticks')
        if not hasattr(self,"scale_cmd"):
            self.scale_cmd = c.register(lambda a,b:self.scale(a,b))
        self.scale = scale
        c.configure(xscrollcommand=self.scale_cmd)
        scale(*c.xview())
