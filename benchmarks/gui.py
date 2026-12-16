"""Tk desktop microbenchmarks. No simulator or third-party packages required."""
import sys
import tempfile
import tkinter as tk
from pathlib import Path
from time import perf_counter

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from gui.app import App,setup_fonts
from gui.config import default_gui_cfg


def main():
    with tempfile.TemporaryDirectory() as folder:
        root=tk.Tk()
        root.withdraw()
        setup_fonts(root)
        dut=dict(module="bench",dut_file="bench.sv",params=[],clk_name="clk",rst_name="rst_n",
                 ports=[dict(name=f"data_{i}",direction="input",text=f"input [31:0] data_{i}") for i in range(10000)])
        app=App(root,Path(folder),dict(dut=dut,gui=default_gui_cfg()))
        def measure(label,fn):
            start=perf_counter()
            fn()
            root.update_idletasks()
            print(f"{label}: {(perf_counter()-start)*1000:.1f} ms")
        measure("10k ports / filter data_99",lambda:app.search_ports("data_99"))
        assert len(app.port_tree.get_children())==111
        data=[dict(sig=f"data_{i}",typ="rand",val="") for i in range(1500)]
        measure("1k constraints / set",lambda:app.t_stim.set_data(data[:1000]))
        measure("500 constraints / append",lambda:app.t_stim.extend(data[1000:]))
        measure("1.5k constraints / validate",app.check)
        assert app.t_stim.get_data()==data
        app.on_close()


if __name__=="__main__":
    main()
