"""Check the extracted observations offline. No commands are launched."""
import hashlib, json, re
from pathlib import Path
root=Path(__file__).resolve().parent
def require(test,which):
    if not test:raise ValueError(which)
cases=json.loads((root/'observations.json').read_text())['cases']
red={'once','once2','once3','stable','held'}
green={'fixed-once','fixed-stable','fixed-held','fixed-gap','fixed-wheel','fixed-wheel2'}
require(set(cases)==red|green|{'original','gap'},'expected cases')
for name,case in cases.items():
    data=(root/(name+'.log')).read_bytes()
    require(hashlib.sha256(data).hexdigest()==case['observations_sha256'],name)
    require(case['exit']==int(name in red),name)
    rows=[x for x in data.decode().splitlines() if x.startswith('ROW ')]
    def sample(label):
        row,=[x for x in rows if x.split()[2]==label]
        require('row 02101' in row,row)
        return row
    def visible(label,expected):
        r=sample(label)
        y,h=map(int,re.search(r'center_in_outer QPoint\(\d+,(-?\d+)\) outer_dims QSize\(\d+, (\d+)\)',r).groups())
        require(('hit true' if expected else 'hit false') in r and (0<=y<h)==expected,r)
    if name.startswith('fixed-wheel'):
        def position(tag):return int(re.search(r'outer (\d+) of',sample(tag))[1])
        require('state loading' in sample('after-wheel') and 'state legacy' in sample('after-load'),name)
        require(position('before-wheel')>position('after-wheel')==position('after-load'),name)
        visible('explicit-reveal',True)
    else:
        visible('final',name not in red)
        if name in red:visible('one-more-click',True)
        if name in green:require('state legacy' in sample('final'),name)
print('13 recorded cases checked. Five pre-fix failures, two pre-fix timing controls, six development-fix passes.')
