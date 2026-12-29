// P07 physical passive clock-domain sampler. It is not CDC or a scoreboard.
// Each instance has an independent observed reset generation and local tick.
// Full simulation uses actual pre-edge clocking input #1step. The explicit
// P07_PROCEDURAL_PROBE compile mode is only a standalone four-state primitive
// probe for tools without clocking blocks; never used in generated top.
module svut_p07_observer #(
    parameter bit NEG_EDGE=0, RESET_ACTIVE=0,
    parameter int GATE_WIDTH=1, TOKEN_WIDTH=8,
    parameter longint unsigned ROW_LIMIT=10000
)(
    input logic clk,reset_pin,armed,
    input logic [GATE_WIDTH-1:0] gates,
    input logic [TOKEN_WIDTH-1:0] token
);
    timeunit 1ns; timeprecision @@P07_PRECISION@@;
    longint unsigned epoch=1,tick=0,ticks_total=0,samples=0,resets=0,unknown_rows=0;
    longint unsigned reset_revision=0,sample_revision=0,emitted_rows=0;
    longint unsigned reset_epoch,reset_tick,reset_time_fs,sample_epoch,sample_tick,sample_time_fs;
    logic reset_value;
    logic [GATE_WIDTH-1:0] sample_gates;
    logic [TOKEN_WIDTH-1:0] sample_token;
    int sample_kind=0;
    bit overflow=0,started=0;
    logic last_reset;
    function automatic longint unsigned physical_fs();
        return longint'(($realtime/1ns)*1000000.0);
    endfunction
    function automatic bit room(longint unsigned n);
        if(n>ROW_LIMIT || emitted_rows>ROW_LIMIT-n)begin overflow=1;return 0;end
        emitted_rows+=n;return 1;
    endfunction
    // Physical asynchronous reset status changes are emitted independently
    // of sampling edges; initial observed state is captured after arm.
    always @(reset_pin or armed) if(armed) begin
        if(!started || reset_pin!==last_reset) begin
            if(started && reset_pin===RESET_ACTIVE && last_reset!==RESET_ACTIVE)epoch++;
            if(reset_pin===RESET_ACTIVE || $isunknown(reset_pin))tick=0;
            started=1;last_reset=reset_pin;
            if(room(1))begin
                reset_epoch=epoch;reset_tick=tick;reset_time_fs=physical_fs();reset_value=reset_pin;
                resets++;if($isunknown(reset_pin))unknown_rows++;
                reset_revision++;
            end
        end
    end
    task automatic sampled(input logic sampled_reset,
                           input logic [GATE_WIDTH-1:0] sampled_gates,
                           input logic [TOKEN_WIDTH-1:0] sampled_token);
        begin : sample_body
        int unsigned unknown_gate_count;
        if(!armed||!started||sampled_reset!==~RESET_ACTIVE)disable sample_body;
        // An asynchronous assertion concurrent with an old pre-edge sample
        // cannot be silently reassigned to the new epoch. Report incomplete.
        if(last_reset!==~RESET_ACTIVE)begin overflow=1;disable sample_body;end
        if(tick==64'hffffffffffffffff || ticks_total==64'hffffffffffffffff)begin overflow=1;disable sample_body;end
        tick++;ticks_total++;
        unknown_gate_count=0;
        for(int j=0;j<GATE_WIDTH;j++)if($isunknown(sampled_gates[j]))unknown_gate_count++;
        if(unknown_gate_count!=0)begin
            if(!room(unknown_gate_count))disable sample_body;
            sample_kind=2;unknown_rows+=unknown_gate_count;
        end else if(&sampled_gates)begin
            if(!room(1))disable sample_body;
            sample_kind=1;samples++;if($isunknown(sampled_token))unknown_rows++;
        end else disable sample_body;
        sample_epoch=epoch;sample_tick=tick;sample_time_fs=physical_fs();
        sample_gates=sampled_gates;sample_token=sampled_token;sample_revision++;
        end
    endtask
    generate
        if(NEG_EDGE)begin:falling
`ifdef SVUT_P07_PROCEDURAL_PROBE
            always @(negedge clk)sampled(reset_pin,gates,token);
`else
            clocking cb @(negedge clk);
                default input #1step;
                input reset_pin,gates,token;
            endclocking
            always @(cb)sampled(cb.reset_pin,cb.gates,cb.token);
`endif
        end else begin:rising
`ifdef SVUT_P07_PROCEDURAL_PROBE
            always @(posedge clk)sampled(reset_pin,gates,token);
`else
            clocking cb @(posedge clk);
                default input #1step;
                input reset_pin,gates,token;
            endclocking
            always @(cb)sampled(cb.reset_pin,cb.gates,cb.token);
`endif
        end
    endgenerate
endmodule
