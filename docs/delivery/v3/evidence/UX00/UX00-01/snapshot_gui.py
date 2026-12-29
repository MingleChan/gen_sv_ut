#!/usr/bin/env python3
"""Rebuild a searchable source inventory of baseline Qt entrypoints; no GUI is executed."""
from pathlib import Path
from subprocess import check_output
import re,csv,sys
D=Path(__file__).resolve().parent
base="c76e597534d13a00383d32b4988d3e9a53d9a8e6"
def git(*args):return check_output(["git",*args],cwd=D.parents[5]).decode("utf-8")
classes={
"menu":r"->addMenu\(|\baddAction\(|\bfileAction\(",
"context":r"customContextMenuRequested|setContextMenuPolicy\(|void (?:\w+::)?(?:appendCaseActions|showTableMenu)\(",
"dialog":r"\b(?:public QDialog|QDialog [A-Za-z_]\w*[(;]|new QDialog[(;]|Q(?:File|Input|Color)Dialog::get\w+|QMessageBox::(?:question|warning|critical|information)\(|QMessageBox \w+\()",
"shortcut":r"new QShortcut\(|setShortcuts?\(|QKeySequence::|Qt::Key_(?:Return|Enter|Space|Tab|F\d|Escape|Delete|Backspace|Up|Down|Left|Right)\b",
"pane":r"\baddTab\(|QDialog::open\(|setWindowTitle\(",
"button":r"new Q(?:Push|Tool|Radio)Button[(;]|\b(?:visualButton|actionButton|button)\([^;{}]*\"",
}
expr={k:re.compile(r) for k,r in classes.items()}
outfile=D/'gui-source-index.tsv'
with outfile.open('w',encoding='utf-8',newline='') as fd:
    w=csv.writer(fd,delimiter='\t',lineterminator='\n')
    w.writerow(['kind','source','baseline_line','enclosing_named_definition_if_found','source_excerpt'])
    for rel in git("ls-tree","-rz","--name-only",base,"--",":(top)native/gui").split('\x00'):
        if not rel.endswith(('.cpp','.hpp','.inc')):continue
        enclosing=''
        for number,line in enumerate(git('show',base+':'+rel).splitlines(),1):
            if line.lstrip().startswith(('//','*','#')):continue
            match=re.match(r'^\s{0,4}(?:\w[\w:<>&*, ]+ )?((?:\w+::)+~?\w+)\s*\([^;]*\)\s*(?:const)?\s*(?:\{|:|$)',line)
            if match:enclosing=match[1]
            for kind,exp in expr.items():
                if exp.search(line):
                    w.writerow([kind,rel,number,enclosing,line.replace('\t',' ').strip()])
print(outfile.name,sum(1 for _ in outfile.open())-1)
