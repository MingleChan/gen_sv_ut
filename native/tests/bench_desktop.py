"""Run under Xvfb with the directory containing gen_sv_ut and desktop_test."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from time import perf_counter
import tkinter as tk

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from gui.app import App, setup_fonts
from gui.config import default_gui_cfg


def measure(name, action, root):
    times = []
    for i in range(21):
        start = perf_counter()
        action(i)
        root.update()
        times.append((perf_counter() - start) * 1000)
    times.sort()
    print(f"Tk {name} {times[10]:.3f} {times[19]:.3f}", flush=True)


def run(build, count):
    print(f"{count} ports / median and p95 in ms", flush=True)
    with tempfile.TemporaryDirectory() as folder:
        project = Path(folder) / "ut"
        # Use a config-only project, keeping the SV scaffold identical for all sizes.
        subprocess.run([build/"gen_sv_ut", "-f", ROOT/"examples/increment.sv", "-o", project],
                       check=True, stdout=subprocess.DEVNULL)
        (project/".ut-state.json").unlink()
        names = [f"data_{i}" for i in range(count)]
        dut = dict(module="bench", dut_file="bench.sv", params=[], clk_name="clk", rst_name="rst_n",
                   ports=[dict(name=n, direction="input", text=f"input [31:0] {n}") for n in names])
        gui = default_gui_cfg()
        gui.update(draft=True, stim=[dict(sig=n, typ="fixed", val="0") for n in names])
        cfg = dict(dut=dut, gui=gui)
        source = project/"ut_gui_config.json"
        source.write_bytes(json.dumps(cfg).encode("utf8"))
        digest = hashlib.sha256(source.read_bytes()).hexdigest()
        print("Input SHA256", digest, flush=True)
        subprocess.run([build/"desktop_test", "--bench", project], check=True)
        assert hashlib.sha256(source.read_bytes()).hexdigest() == digest
        root = tk.Tk()
        setup_fonts(root)
        app = App(root, project, json.loads(source.read_bytes()))
        root.geometry("1180x810")
        app.tabs.select(0)
        root.update()
        assert app.tabs.index("current") == 0 and app.port_tree.winfo_ismapped()
        assert len(app.port_tree.get_children()) == count
        measure("filter", lambda i: app.search_ports(f"data_{i % 10}"), root)
        assert len(app.port_tree.get_children()) == 1
        app.tabs.select(2)
        root.update()

        assert app.tabs.index("current") == 2 and app.t_stim.tree.winfo_ismapped()
        assert len(app.t_stim.rows) == count

        def edit(i):
            app.t_stim.rows[0].vars["val"].set(str(i+1))
            app.check()

        measure("edit", edit, root)
        assert app.t_stim.rows[0].vars["val"].get() == "21"
        app.on_close()


if __name__ == "__main__":
    for n in (100, 1000, 10000):
        run(Path(sys.argv[1]).resolve(), n)
