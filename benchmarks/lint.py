"""Development only. Run in a generated sim/ directory."""
import pyslang as sv

def check():
    d = sv.driver.Driver()
    d.addStandardArgs()
    if not (d.parseCommandLine('slang +define+UT_ENABLE_SVA --timescale 1ns/1ps --top tb_top -f ../rtl/rtl.f -f ../tb/tb.f')
            and d.processOptions() and d.parseAllSources()):
        return False
    return d.runFullCompilation()

if __name__ == '__main__':
    raise SystemExit(not check())
