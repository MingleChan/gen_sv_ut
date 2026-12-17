"""Run with a display. Measures actual Tk events through idle repaint, in ms."""
import statistics
import sys
import tempfile
import tkinter as tk
from pathlib import Path
from time import perf_counter

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from gui.app import App, setup_fonts
from gui.config import default_gui_cfg


def main(count):
    def measure(title, action):
        times = []
        for i in range(21):
            start = perf_counter()
            action(i)
            root.update_idletasks()
            times.append(1000 * (perf_counter() - start))
        print(f"{title:24} median {statistics.median(times):6.2f}   p95 {sorted(times)[-2]:6.2f}")

    with tempfile.TemporaryDirectory() as folder:
        root = tk.Tk()
        setup_fonts(root)
        names = [f"data_{i}" for i in range(count)]
        dut = dict(module="bench", dut_file="bench.sv", params=[], clk_name="clk", rst_name="rst_n",
                   ports=[dict(name=n, direction="input", text=f"input [31:0] {n}") for n in names])
        gui = default_gui_cfg()
        gui.update(instrs=[dict(name=f"op{i}", lat=str(i), cond=n) for i, n in enumerate(names[:80])],
                   stim=[dict(sig=n, typ="fixed", val="0") for n in names],
                   cases=[dict(name=n, kind="op0", rm_code="check_a = 1;\n"*40) for n in names[:400]])
        app = App(root, Path(folder), dict(dut=dut, gui=gui))
        root.update()
        measure("filter", lambda i: app.search_ports(f"data_{i % 10}"))
        for tab, table in enumerate(app.tables, 1):
            app.tabs.select(tab)
            root.update()
            def click(i):
                x, y, w, h = table.tree.bbox(table.rows[i % 2].id, "#1")
                for event in ("<Button-1>", "<ButtonRelease-1>"):
                    table.tree.event_generate(event, x=x+w//2, y=y+h//2)
            measure(f"table {tab} click", click)
            table.finish()
            measure(f"table {tab} open editor", lambda i: table.edit(table.rows[i % 2], 0))
            table.finish()
        app.tabs.select(2)
        root.update()
        def change(i):
            app.t_stim.rows[0].vars["val"].set(str(i+1))
            app.check()
        measure("edit + validate", change)
        if "one" in app.t_stim.tree["columns"]:
            def preset(i):
                tree = app.t_stim.tree
                x,y,w,h = tree.bbox(app.t_stim.rows[0].id, "one" if i%2 else "zero")
                target = tree.winfo_containing(tree.winfo_rootx()+x+w//2, tree.winfo_rooty()+y+h//2)
                for event in ("<Enter>", "<Button-1>", "<ButtonRelease-1>", "<Leave>"):
                    target.event_generate(event, x=target.winfo_width()//2, y=target.winfo_height()//2)
            measure("quick preset", preset)
            assert app.t_stim.rows[0].vars["val"].get() == "32'd0"
            from gui.signals import Overrides
            custom = Overrides(root, names, app.widths, [], {})
            custom.place(x=5, y=5, width=760, height=420)
            root.update()
            measure("custom filter", lambda i: custom.signals.query.set(f"data_{i%10}"))
            custom.signals.query.set("")
            measure("custom value", lambda i: custom.click("data_0", "置 1" if i%2 else "置 0"))
            custom.destroy()
        app.on_close()


if __name__ == "__main__":
    for size in (100, 1000, 10000):
        print(size, "ports")
        main(size)
