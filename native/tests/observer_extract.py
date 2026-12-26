"""Icarus adapter for generated OBS methods. No class or mailbox simulation."""
import re


def section(text, begin, end):
    assert text.count(begin) == 1, begin
    part = text[text.index(begin):]
    return part[:part.index(end)]


def method(text, prefix):
    return section(text, prefix, "endfunction") + "endfunction\n"


def extract(project):
    env = project / "tb/env"
    protocol = (env / "dut_protocol.sv").read_text(encoding="utf8")
    mon = (env / "dut_monitor.sv").read_text(encoding="utf8")
    container = (env / "dut_env.sv").read_text(encoding="utf8")
    base = (project / "tb/tests/base_test.sv").read_text(encoding="utf8")

    # Retain the generated preprocessor binding and the actual field name.
    binding = re.findall(r"(?m)^ *`define \w+_SVUT_OUT_VALID \w+$", protocol)
    hooks = "\n".join(binding) + "\n" + method(protocol, "static function string physical_valid_field")
    hooks += method(protocol, "static function logic physical_out_valid")
    hooks = hooks.replace("static function", "function automatic").replace("dut_vif_t vif", "bit dummy")
    hooks = hooks.replace("vif.mon_cb.", "")

    # Flatten monitor state. A bitset suffices for bounded single-channel deadlines.
    state = section(mon, "local string valid_field;", "int unsigned         in_pkt_cnt")
    state = state.replace("local ", "")
    checks = section(mon, "virtual function bit has_pending_out_windows", "virtual function void on_reset")
    checks = checks.replace("virtual function", "function automatic").replace("local function", "function automatic")
    checks = checks.replace("due.num() != 0", "(|due)")
    reset = section(mon, "due.delete();", "while (mon2scb_mbx").replace("due.delete();", "due = '0;")
    guard = section(mon, "if (vif.is_reset_active()", "in_fire =")
    guard = guard.replace("vif.is_reset_active()", "!rst_n").replace("vif.mon_cb.ut_enabled", "enabled")
    guard = guard.replace("continue;", "return;")
    schedule = section(mon, "due[tick +", ";").replace("latencies[k][b]", "latency")
    schedule = schedule.replace(".push_back(k)", " = 1'b1")
    sample = section(mon, "sample_tick = tick;", "if (claims.size())")
    sample = (sample.replace("due.exists(tick)", "due[tick]")
              .replace("due[tick].size() == 1", "!shared").replace("kinds[due[tick][0]]", "channel")
              .replace("dut_protocol::", "").replace("observe_valid(has_due", "samples++; observe_valid(has_due")
              .replace("claims.delete();", "nclaims = 0;")
              .replace("is_out_handshake(vif, 1'b1)", "filter_ok")
              .replace("claims = due[tick];", "nclaims = shared ? 2 : 1;")
              .replace("due.delete(tick);", "due[tick] = 0;"))
    stamp = section(mon, "out_txn.svut_cycle =", ";").replace("out_txn.svut_cycle", "last_cycle")
    assert mon.index("out_txn.svut_cycle") < mon.index("mon2scb_mbx.put(out_txn)")
    assert mon.index("due[tick +") < mon.index("sample_tick = tick;")
    assert "is_out_handshake(vif, 1'b1)" in mon and "return auto_out_fire;" in protocol

    # Keep real verdict and drain logic, substitute idle peers and a counting logger.
    verdict = method(container, "virtual function bit drained()")
    verdict += method(container, "virtual function bit check_and_report()")
    verdict = (verdict.replace("virtual function", "function automatic").replace("mon.", "")
               .replace("scb.is_idle()", "1'b1").replace("scb.check_and_report()", "scb_result")
               .replace("scb.bypass_check", "bypass_check").replace("log.error_cnt", "error_cnt")
               .replace("cov.report();", "").replace("log.report_summary();", ""))
    verdict = re.sub(r"foreach \(rm_q.*", "", verdict)
    verdict = re.sub(r"log\.error\(.*?;", "error_cnt++;", verdict, flags=re.S)
    drain = section(base, "virtual task wait_drain()", "endtask") + "endtask"
    drain = (drain.replace("virtual task", "task automatic").replace("@(negedge vif.clk);", "beat();")
             .replace("env.drained()", "drained()").replace("break;", "cyc = max_drain;")
             .replace('log.error(name, "DRAIN TIMEOUT");', "error_cnt++;"))
    drain = re.sub(r"void'\(\$value\$plusargs.*", "", drain)
    assert "test_pass = env.check_and_report();" in base
    return f"""
{hooks}
{state}
{checks}
task automatic reset_state;
    {reset}
endtask
function automatic void sample_pins();
    {guard}
    if (valid_i) {schedule};
    {sample}
    if (nclaims != 0) begin
        delivered += nclaims;
        {stamp};
    end
endfunction
{verdict}
{drain}
"""
