#!/usr/bin/env python3
"""Audit controlled F3 mixed-bucket UI mechanism ONLY, never site proof."""
import argparse
import collections
import hashlib
import json
import re
from pathlib import Path
import xml.etree.ElementTree as ET


def main():
    p=argparse.ArgumentParser()
    p.add_argument('--junit',type=Path,required=True)
    p.add_argument('--verbose-log',type=Path,required=True)
    p.add_argument('--evidence',type=Path,required=True)
    a=p.parse_args()
    tests=[x for x in ET.parse(a.junit).getroot().findall('.//testcase') if x.get('name')=='regress_policy_mixed_ui']
    assert len(tests)==1 and tests[0].get('status')=='run' and tests[0].find('failure') is None and tests[0].find('skipped') is None
    raw=a.verbose_log.read_text()
    prefix=re.search(r'(?m)^(\d+): Test command:.*regress_policy_mixed_ui_test',raw)
    assert prefix,'missing exact mixed UI command'
    prefix=prefix.group(1)+':'
    groups=collections.defaultdict(list)
    for line in raw.splitlines():
        if not line.startswith(prefix):continue
        text=line[len(prefix):].lstrip()
        if text.startswith('{'):
            row=json.loads(text)
            if isinstance(row,dict) and 'phase' in row:groups[row['phase']].append(row)
    rows=groups['actual-controlled-mixed-presentation']
    expected={('strict',False):(False,False,False),('allow-smoke',False):(True,True,False),('allow-smoke',True):(False,True,True)}
    assert len(rows)==3 and {(x['policy'],x['extra-error']) for x in rows}==set(expected)
    for x in rows:
        accepted,smoke_hidden,error_visible=expected[x['policy'],x['extra-error']]
        assert x['pure-aggregate-accept'] is accepted and x['formal-row-hidden-on-only-unpassed']
        assert x['smoke-row-hidden-on-only-unpassed'] is smoke_hidden and x['error-row-visible'] is error_visible
        assert not x['actual-process'] and not x['site-authority'] and not x['trusted-regression-accepted']
        for label in ['正式通过 1','冒烟通过 1','未检查 0','失败 0','超时 0',f'错误 {int(x["extra-error"])}']:
            assert label in x['displayed']
        assert ('严格判定（冒烟不计成功）' if x['policy']=='strict' else '本次允许冒烟（不授予正式通过）') in x['displayed']
    geometry=groups['actual-status-cell-geometry']
    assert len(geometry)==3 and {(x['policy'],x['extra-error']) for x in geometry}==set(expected)
    for x in geometry:
        assert x['full-status-cell-readable']
        assert x['user-dragged'] is (not x['default-readable'])
        assert x['default-readable'] or x['final-left-width']>x['default-left-width']
    shots=groups['controlled-actual-ui-screenshot']
    names={f'F3-{policy}{"-plus-error" if error else "-mixed"}-{step}' for policy,error in expected for step in ('default','all','filtered')}
    assert len(shots)==9 and {x['id'] for x in shots}==names and all(x['not-site-proof'] for x in shots)
    from PIL import Image
    hashes={}
    for name in sorted(names):
        path=a.evidence/(name+'.png')
        with Image.open(path) as im:
            im.load();assert im.width>=320 and im.height>=250
        hashes[name]=hashlib.sha256(path.read_bytes()).hexdigest()
    # Default and adjusted images may legitimately coincide if all
    # statuses were already readable; the six action states must differ.
    assert len({value for name,value in hashes.items() if not name.endswith('-default')})==6
    print(json.dumps({'fixture':'F3 controlled transport and actual production UI ONLY','pure-policy-cases':3,'actual-visible-filter-cases':3,'screenshots-sha256':hashes,'actual-site-formal':False},ensure_ascii=False,indent=2))


if __name__=='__main__':main()
