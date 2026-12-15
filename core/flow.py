"""Pin ownership and sampled flow control shared by CLI and Tk."""
import json
import re

ROLES = dict(in_valid='input', in_ready='output', in_stall='output',
             out_valid='output', out_ready='input', out_stall='input',
             freeze='output')
BLOCK = re.compile(r'    // FLOW (\{[^\n]*\})\n.*?    // END FLOW', re.S)


def render(flow, pins):
    flow = {k:v for k,v in flow.items() if v}
    for role, pin in flow.items():
        if role not in ROLES or pins.get(pin) != ROLES[role]:
            raise ValueError(f'{role}: {pin} must be a scalar {ROLES.get(role)} port')
    for side in ('in','out'):
        if all(f'{side}_{k}' in flow for k in ('ready','stall')):
            raise ValueError(f'{side}: select ready or stall')
    if len(set(flow.values())) != len(flow):
        raise ValueError('Each handshake pin must have a single role')
    sink = flow.get('out_ready') or flow.get('out_stall')
    # Without an output-valid pin, sink backpressure freezes the whole pipeline.
    enables = ('freeze',) if 'out_valid' in flow else ('freeze','out_ready','out_stall')

    def condition(*roles):
        return ' && '.join(f"(vif.mon_cb.{flow[k]} === 1'b{int(k.endswith(('valid','ready')))})"
                           for k in roles if k in flow) or "1'b1"
    drive = f"vif.drv_cb.{sink} <= {'!' if 'out_stall' in flow else ''}ready;" if sink else ''
    valid = f"txn.{flow['in_valid']} = 1'b1;" if 'in_valid' in flow else ''
    return f"""    // FLOW {json.dumps(flow,sort_keys=True)}
    localparam bit ELASTIC = {int('out_valid' in flow)};
    localparam bit GATED = {int(bool(flow))};
    localparam string SINK = "{sink or ''}";
    static function bit advancing(dut_vif_t vif);
        return {condition(*enables)};
    endfunction
    static function bit accepting(dut_vif_t vif);
        return advancing(vif) && {condition('in_ready','in_stall','in_valid')};
    endfunction
    static function bit present(dut_vif_t vif);
        return {condition('out_valid')};
    endfunction
    static function bit retiring(dut_vif_t vif);
        return {condition('out_valid','out_ready','out_stall')};
    endfunction
    static function void prepare(dut_txn txn);
        {valid}
    endfunction
    static task drive_sink(dut_vif_t vif, bit ready);
        {drive}
    endtask
    // END FLOW""".replace("        \n", "\n")
