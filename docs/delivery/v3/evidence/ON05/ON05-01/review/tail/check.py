"""Inspect archived Qt captures without opening a GUI or executing the test fixture."""
from pathlib import Path
from PIL import Image
from collections import Counter
import hashlib, json, sys

root=Path(__file__).resolve().parent
def require(ok,why):
    if not ok: raise ValueError(why)
def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()
def high(p,theme):
    # Only for this specific Qt theme and its first-error background.
    needle=bytes((254,226,226) if theme=='light' else (76,29,36))
    with Image.open(p) as im:
        require(im.mode=='RGB',p)
        b=im.tobytes()
        pixels=[]
        i=-3
        while (i:=b.find(needle,i+3))>=0:
            if i%3==0: pixels.append(i//3)
        require(pixels,p)
        x=[n%im.width for n in pixels]
        y=[n//im.width for n in pixels]
        return [min(x),min(y),max(x),max(y)]
def check():
    archive=json.loads((root/'candidate4.json').read_bytes())
    rows={r['frame']:r for r in archive}
    require(len(rows)==len(archive)==36,'profile count')
    classes=Counter()
    for tag,r in rows.items():
        bounds=r['highlight_bounds']
        observed=bounds[3]-bounds[1]+1
        require(observed==r['visible_height'] and observed/r['dpr']==r['logical_height'],tag)
        label='edge only' if r['logical_height']<=1 else 'partial' if r['logical_height']<16 else 'whole band'
        expected='whole band'
        if tag.endswith('-light') and tag.startswith('logical-800x560'): expected='edge only'
        elif tag.endswith('-light') and tag.startswith(('logical-1280x760','left-100')): expected='partial'
        require(label==expected,tag)
        classes[label]+=1
        if len(sys.argv)>1:
            p,=Path(sys.argv[1]).glob('*/'+tag+'-129bit-tail-visible.png')
            require(sha(p)==r['sha256'] and high(p,tag.split('-')[-1])==bounds,p)
    require(classes=={'edge only':4,'partial':5,'whole band':27},classes)
    print('Archived highlight heights:',dict(classes))
    meta=json.loads((root/'runs.json').read_bytes())
    for stage,info in meta.items():
        require(set(info['cases'])=={'compact','medium','alternate'},stage)
        for name,s in info['cases'].items():
            p=root/stage/(name+'.jsonl')
            require(sha(p)==s['trace_sha256'] and s['exit']==0,p)
            events=[json.loads(l) for l in p.read_bytes().splitlines()]
            def at(tag):
                v,=[r for r in events if r['why']==tag]
                require(v['focus'] and v['pos']==137 and v['cursorH']==17 and v['phase']=='tail-observe',tag)
                return v
            final=at('settled')
            require(final['ms']-at('captured')['ms']>=430,p)
            expected=17 if stage!='base' else 14 if name=='medium' else 1
            require(final['visibleH']==expected and at('left-right')['visibleH']==17,p)
            if stage!='base':
                for label in ['predicate','captured','settled']:
                    r=at(label)
                    require(r['visibleH']==17 and r['historyContentScroll'][0]<=r['cursorY'] and
                          r['cursorY']+16<=r['historyContentScroll'][1],(p,label))
            if name!='alternate':
                require(at('wheel')['visibleH']==0 and at('reactivate')['visibleH']==17,p)
                png=root/stage/(name+'.png')
                bounds=high(png,'light')
                require(sha(png)==s['frame_sha256'] and bounds[3]-bounds[1]+1==expected,png)
        print(stage,'3 traces and 2 screenshots checked')
if __name__=='__main__':check()
