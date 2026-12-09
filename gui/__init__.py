# -*- coding: utf-8 -*-
"""gui - tkinter (stdlib only) GUI front-end for gen_sv_ut generated UT environments."""


def launch_gui(out_dir, dut_info=None) -> int:
    """Open the GUI for an existing UT directory. Returns a process exit code.

    dut_info: optional DutInfo object from gen_sv_ut (refreshes the DUT section of the
    saved config); when None the DUT description is read from the saved config.
    """
    from .app import launch
    return launch(out_dir, dut_info)
