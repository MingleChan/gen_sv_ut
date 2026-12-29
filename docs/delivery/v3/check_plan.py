#!/usr/bin/env python3
"""Validate plan references and evidence registration. Does not run SVUT."""
from pathlib import Path
import csv, argparse, re, sys
from collections import Counter

root=Path(__file__).resolve().parent
def require(cond,msg):
    if not cond:
        raise ValueError(msg)

def read(name,n,key):
    with (root/(name+'.psv')).open(encoding='utf-8-sig',newline='') as f:
        rows=list(csv.reader(f,delimiter='|',quoting=csv.QUOTE_NONE))
    require(len(rows)>1 and all(len(r)==n and all(x.strip() for x in r) for r in rows),name+' 列数不符或有空字段')
    data={r[key]:r for r in rows[1:]}
    require(len(data)==len(rows)-1,name+' 键重复')
    return data

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--ready',action='store_true')
    parser.add_argument('--gate',choices=['core','usability','formal','all'])
    opts=parser.parse_args()
    ts=read('requirements',10,0)
    ac=read('acceptance',6,0)
    progress=read('progress',8,0)
    routes=read('routes',7,1)
    trace=read('trace92',7,0)
    require((len(ts),len(ac),len(routes),len(trace))==(21,43,28,92),'计划规模不符，检查遗漏或未审阅的基线变更')
    require(Counter(x[2] for x in ts.values())=={'P0':15,'P1':6},'级别分布不符')
    require({x[0] for x in trace.values() if x[2]=='新增'}==set('B02 P08 P09 P10 S13 S14 F10 F11 D08 D09 D10 C05 U05 E06 E07 E08'.split()),'16 个新增项有误')
    require(set(ac)==set(progress),'验收记录键不匹配')
    require(all(r[-1] in ts for r in routes.values()) and all(r[5] in ts for r in trace.values()),'追踪表存在未知需求')
    require(all(r[1] in ts and k.startswith(r[1]+'-') for k,r in ac.items()),'孤立 AC')
    deps={}
    for k,r in ts.items():
        deps[k]=set(r[4].split())-{'-'}
        require(deps[k]<=ts.keys() and all(int(ts[x][1])<=int(r[1]) and ts[x][2]<=r[2] for x in deps[k]),k+' 前置缺失或跨波次/优先级倒挂')
        require(set(r[5].split())<=trace.keys(),k+' 未知 v2 ID')
        refs=[a for a,c in ac.items() if c[1]==k]
        require(len(refs)>=2 and refs==r[9].split(),k+' AC 绑定错误')
    remaining=set(ts)
    while remaining:
        batch={k for k in remaining if not deps[k]&remaining}
        require(batch,'依赖环 '+str(sorted(remaining)))
        remaining-=batch
    for a,r in progress.items():
        state=r[1]
        require(state in {'TODO','RUNNING','PASS','FAIL','BLOCKED'},a+' 未知状态')
        if state in {'FAIL','BLOCKED'}:
            require(r[7]!='-',a+' 缺少阻塞或偏差原因')
        if state in {'PASS','FAIL'}:
            require('-' not in r[2:7] and re.fullmatch('[a-fA-F0-9]{7,64}',r[2]),a+' 缺少实测或提交信息')
            base=(root/'evidence'/ac[a][1]/a).resolve()
            path=(root/r[6]).resolve()
            require(not Path(r[6]).is_absolute() and root in base.parents and base in path.parents and path.is_file() and path.stat().st_size>0,a+' 证据文件缺失或位置错误')
    done={k for k,r in ts.items() if all(progress[a][1]=='PASS' for a in r[9].split())}
    for k in ts:
        if any(progress[a][1] in {'RUNNING','PASS'} for a in ts[k][9].split()):
            require(deps[k]<=done,k+' 前置未关闭')
    print('结构正确。21 个实施包，43 条 AC，28 个迁移动作，92 项追踪。已登记完成 '+str(len(done))+'/21。')
    if opts.ready:
        ready=[k for k in ts if k not in done and deps[k]<=done and any(progress[a][1] in {'TODO','FAIL','RUNNING'} for a in ts[k][9].split())]
        print('依赖已满足且有可执行用例  '+' '.join(ready))
    if opts.gate:
        core={k for k,r in ts.items() if r[2]=='P0' and k not in {'VA01','VA02'}}
        scope={'core':core,'usability':core|{'VA01'},'formal':core|{'VA02'},'all':set(ts)}[opts.gate]
        if scope-done:
            print('尚未满足 '+opts.gate+'  '+ ' '.join(k for k in ts if k in scope-done))
            return 1
        print('验收登记齐全，仍须核对证据内容。')
    return 0
if __name__=='__main__':
    try:
        sys.exit(main())
    except (ValueError, OSError, IndexError, KeyError, csv.Error) as exc:
        print('检查失败  '+str(exc),file=sys.stderr)
        sys.exit(2)
