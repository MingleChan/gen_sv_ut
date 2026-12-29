#!/usr/bin/env python3
"""Recheck the *historical* v3 starting snapshot. This is not a facility, GUI or simulation test."""
import csv
import pathlib
import re
import subprocess

TOP = pathlib.Path(subprocess.check_output(['git', 'rev-parse', '--show-toplevel'], text=True).strip())
HERE = pathlib.Path(__file__).resolve().parent
BASE='c76e597534d13a00383d32b4988d3e9a53d9a8e6'
PLAN='565deee23ef02e887689756aa7adebb39a4e7940'
V2='036e99d4c9c92e133cd784620f70bd04abe78dff'
def git(*a):
    return subprocess.check_output(['git','-C',str(TOP),*a],text=True).strip()
def check(v,msg):
    if not v:raise ValueError(msg)
def rows(p,delim='\t'):
    return list(csv.reader(p.splitlines(), delimiter=delim, quoting=csv.QUOTE_NONE))[1:]
def cat(commit,p):
    return git('show',commit+':'+p)
def main():
    spec='native/tests/roadmap_contract/spec.psv'
    docs='docs/delivery/spec.psv'
    hashes=[git('rev-parse', commit+':'+path) for commit,path in [(PLAN,docs),(V2,spec),(BASE,spec)]]
    print('plan v2 v3 authoritative blobs:',*hashes)
    check(len(set(hashes))==1, 'contract bytes differ')
    published=rows(cat(BASE,spec),'|')
    old=rows(cat(BASE,docs),'|')
    given=rows(cat(BASE,'docs/delivery/v3/trace92.psv'),'|')
    t=rows((HERE/'cli-and-trace.tsv').read_text())
    extra=rows((HERE/'added16.tsv').read_text())
    tasks=rows((HERE/'cli-tasks.tsv').read_text())
    check(len(published)==len(given)==len(t)==92,'trace count/duplicates')
    keys={r[0] for r in published}
    check(len(keys)==92 and keys=={r[0] for r in t}=={r[0] for r in given},'trace identities')
    check(len(old)==76 and len(extra)==16 and {r[0] for r in extra} == keys-{r[0] for r in old},'relative-to-76 additions')
    check(extra==[row for row in t if row[2]=='新增'],'added16 detail drift')
    files=set(git('ls-tree','-r','--name-only',BASE).splitlines())
    for r in t:
        check(set(r[9].split())<=files, r[0]+': bad source ref')
        check(all('native/tests/'+test in files for test in r[10].split() if test!='-'),r[0]+': bad test ref')
    src=cat(BASE,'native/cli/main.cpp')
    body=src.split('int run(const std::vector<string>& args) {',1)[1].split('\n#ifdef _WIN32',1)[0]
    commands=set(re.findall(r'args(?:\[0\]|\.front\(\))\s*==\s*"([^"]+)"',body))
    known={r[3][5:].split()[0] for r in tasks}
    check(commands <= known, 'missing top-level commands: '+str(commands-known))
    groups={
        'project-ir':'create validate inspect preview migrate generate patch assertions scenario-coverage multiclock dpi-model',
        'uvs':'regress report compile',
        'backend':'matrix declare table-layout quick',
        'script-golden':'plan-input generate capture plan-compare compare verify',
        'ai':'diagnose draft coverage-suggestions capabilities plan send cancel verify',
        'ai draft':'plan prepare apply-assertions export-vectors verify',
        'ai coverage-suggestions':'inspect preview',
        'parameter-sweep':'plan run cancel resume status','blueprint':'list generate preview run',
        'evidence':'plan export verify','coverage-merge':'capture capture-matrix summarize locate',
        'coverage':'analyze validate-plan gap','coverage gap':'preview code-preview apply verify',
        'code-coverage':'capabilities snapshot import inspect source verilator-plan verilator-run',
        'golden':'binding validate compare-log','fixed-point':'evaluate compare sv golden',
        'scenario':'run shrink verify INPUT --help','vectors':'import arithmetic --help',
        'cache':'explain','multiclock':'inspect',
    }
    for root,verbs in groups.items():
        found={words[len(root)+1:].split()[0] for row in tasks if (words:=row[3][5:]).startswith(root+' ')}
        check(set(verbs.split())<=found,'missing subcommand: '+root+' '+str(set(verbs.split())-found))
    check(len(tasks)==len(set(r[0] for r in tasks)), 'duplicate task ID')
    for r in tasks:
        check(r[1]!='' and set(r[1].split())<=keys, r[0]+': unknown v2 ID')
        match=re.fullmatch(r'([^:]+):(\d+) (.*)',r[4])
        check(match is not None and match[1] in files,r[0]+': bad handler')
        check(match[3] in cat(BASE,match[1]).splitlines()[int(match[2])-1],r[0]+': invalid handler location')
    print('snapshot:',BASE,'; source-bound top-level commands:',len(commands),' ; expanded CLI operations:',len(tasks))
    print('authoritative IDs:',len(keys),'; legacy:',len(old),'; added:',len(extra))
    print('Static inventory verified; no runtime, GUI usability, commercial signoff, or PASS claim.')
if __name__=='__main__':
    main()
