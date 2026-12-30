"""Separate control runs. These do not upgrade the candidate2 result."""
from review import *
wk=Path('/workspace/qa/wave4')
e=wk/'candidate2/ux04-keyboard-evidence'
s=obj(e/'summary.json')
images=list(e.rglob('*.png'))
check(len(s)==17 and len(images)==216 and sum(len(x['measured']['matrix']) for x in s)==18,'keyboard matrix')
check(all(x['studio']=='PASS' and x['probe']=='PASS' for x in s),'keyboard suite')
check(all(len([p for p in images if '-'+theme+'-' in p.name])==108 for theme in ['dark','light']),'theme counts')
earlier=wk/'release/ON05/ON05-01/before/2d5c375/xcb/on05_f4_ui.log'
slow=[json.loads(l)['ns'] for l in earlier.read_text().splitlines() if l.startswith('{"action":"stable-save"') and json.loads(l)['ns']>10**9]
check(slow==[1019530150],slow)
cli=wk/'cli-green'
subject=(cli/'subject').read_text().strip()
xml=ET.parse(cli/'results.xml').findall('testcase')
skips={e.get('name') for e in xml if e.find('skipped') is not None}
check(len(xml)==93 and skips=={'formal_authority_provider_namespace','regress_policy_mapped_authority'},skips)
check(all(e.find('failure') is None and e.find('error') is None for e in xml),'CLI failures')
check(int((cli/'counts.exit').read_text())==1 and int((cli/'ctest.exit').read_text())==0,'expected CLI exit codes')
check(obj(cli/'counts.json')['totals']=={'PASS':91,'SKIPPED':2},'CLI totals')
tiny=wk/'gp02-800-release'
check((tiny/'subject').read_text().strip()==subject and int((tiny/'test.exit').read_text())==0,'gp02 extra')
g=gp02(tiny/'out',obj(tiny/'check.json'))
print(json.dumps(dict(candidate2=dict(keyboard_configurations=len(s),captures=len(images),measured_screens=18,themes=2),
    historical_2d5c375_slow_ns=slow,separate_runs=dict(subject=subject,cli_skips=sorted(skips),cli_totals=obj(cli/'counts.json')['totals'],
    GP02_xcb800=g)),ensure_ascii=False,indent=2))
