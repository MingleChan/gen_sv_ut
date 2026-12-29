#!/usr/bin/env python3
"""Compile observation against same CMake/Ninja-linked real Studio library. No checkout changes."""
import argparse, pathlib, shlex, subprocess, tempfile
parser=argparse.ArgumentParser()
parser.add_argument('build',type=pathlib.Path,help='baseline GUI CMake/Ninja tree (svut, svut_desktop and test target configured)')
parser.add_argument('rtl',type=pathlib.Path,help='baseline examples/increment.sv')
parser.add_argument('--prepare-only',action='store_true',help='check probe compiles; is NOT runtime evidence')
a=parser.parse_args(); build=a.build.resolve(); src=pathlib.Path(__file__).with_name('gui_probe.cpp').resolve()
cmds=subprocess.check_output(['ninja','-t','commands','task_workspace_ui_test'],cwd=build,text=True).splitlines()
compile_cmd=next(shlex.split(x) for x in cmds if x.endswith('/native/tests/task_workspace_ui.cpp'))
link=next(shlex.split(x)[2:-2] for x in reversed(cmds) if x.startswith(': && ') and ' -o task_workspace_ui_test ' in x)
with tempfile.TemporaryDirectory(prefix='svut-ux00-observe-') as folder:
    tmp=pathlib.Path(folder);obj=tmp/'observe.o';binary=tmp/'observe'
    subprocess.run(compile_cmd[:compile_cmd.index('-MD')]+['-c',str(src),'-o',str(obj)],cwd=build,check=True)
    if not a.prepare_only:
        arg=next(x for x in link if x.endswith('/native/tests/task_workspace_ui.cpp.o'))
        link[link.index(arg)]=str(obj);link[link.index('-o')+1]=str(binary)
        subprocess.run([x for x in link if not x.startswith('-Wl,--dependency-file=')],cwd=build,check=True)
        subprocess.run([str(binary),str(build/'svut'),str(a.rtl.resolve())],check=True,timeout=90)
