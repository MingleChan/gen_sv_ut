"""Copy common hooks from a legacy project into a separate new UT."""
import argparse
import difflib
from pathlib import Path
import re

from .output import STATE, commit


def migrate(source, target, apply=False):
    if not (target/STATE).is_file() or source.resolve() == target.resolve():
        raise ValueError('Generate a separate target with the new generator first')
    changes = {}
    for component, names in {
        'protocol': ('get_instruction_table','is_kind_head','is_in_handshake','is_out_handshake','apply_ctrl_defaults'),
        'rm': ('calc_expected','calc_pipe_expected','calc_multicycle'),
    }.items():
        key = f'tb/env/dut_{component}.sv'
        old = (source/key).read_text(encoding='utf8')
        current = (target/key).read_text(encoding='utf8')
        merged = current
        for name in names:
            pattern = re.compile(rf'^[ \t]*(?:static|virtual) function[^\n]*\b{name}\s*\(.*?;\n(.*?)^[ \t]*endfunction\b',re.M|re.S)
            prior, new = pattern.findall(old),pattern.search(merged)
            if len(prior)!=1 or not new:
                raise ValueError(f'{key}: missing or ambiguous hook {name}')
            body = prior[0]
            if name=='is_kind_head' and re.sub(r'//[^\n]*','',body).strip()=="return 1'b0;":
                continue
            tag = re.search(r'// USER_CODE_BEGIN: (\w+)',new[1])
            if tag and 'USER_CODE_BEGIN:' not in body:
                prefix = new[1].split('// USER_CODE_BEGIN:')[0].rstrip()
                if prefix and not body.startswith(prefix):
                    raise ValueError(f'{name}: custom initialization, merge manually')
                body = new[1].split('// USER_CODE_BEGIN:')[0] + '// USER_CODE_BEGIN: '+tag[1]+'\n' + body[len(prefix):].lstrip('\n') + '        // USER_CODE_END: '+tag[1]+'\n'
            merged = merged[:new.start(1)]+body+merged[new.end(1):]
        if merged!=current:
            changes[key]=merged
            print(''.join(difflib.unified_diff(current.splitlines(True),merged.splitlines(True),key,'merged/'+key)))
    if apply:
        commit(target,changes)
    print('Only protocol and RM hooks considered. Review custom tests, constraints, includes and other edits separately.')


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source',type=Path)
    parser.add_argument('target',type=Path)
    parser.add_argument('--apply',action='store_true')
    args=parser.parse_args()
    migrate(args.source,args.target,args.apply)
