// Test-only dual-clock functional fixture. This is intentionally NOT a CDC
// implementation/signoff specimen: the two auxiliary observers read real
// physical outputs, including a replay across an independent secondary reset.
module p07_dual_clock_dut(
    input logic clk, rst_n, req_valid,
    output logic req_ready,
    input logic [7:0] req_data,
    output logic rsp_valid,
    input logic rsp_ready,
    output logic [7:0] rsp_data,
    input logic aux_clk, aux_rst,
    output logic aux_v,
    output logic [7:0] aux_token,
    input logic coinc_clk, coinc_rst_n,
    output logic coinc_v,
    output logic [7:0] coinc_token
);
    timeunit 1ns; timeprecision 1ps;
    logic [7:0] latest=0;
    logic [15:0] serial=0, seen=0;
    logic delayed_duplicate=0;
    bit duplicate_target=0, drop_target=0, corrupt_primary=0;
    initial begin
        duplicate_target=$test$plusargs("DUP_TARGET");
        drop_target=$test$plusargs("DROP_TARGET");
        corrupt_primary=$test$plusargs("CORRUPT_PRIMARY");
    end

    // Ordinary real P08 zero-latency primary data path. The RM in the test
    // independently calculates the specified XOR, not the observed output.
    assign req_ready=rsp_ready;
    assign rsp_valid=req_valid;
    assign rsp_data=req_data ^ 8'h55 ^ (corrupt_primary ? 8'h01 : 8'h00);
    always @(posedge clk or negedge rst_n) begin
        if(!rst_n) begin latest<=0;serial<=0;end
        else if(req_valid && req_ready) begin latest<=req_data;serial<=serial+1;end
    end

    // Actual auxiliary output, sampled on the independently clocked falling
    // edge. Updating the register with NBA leaves the old physical values
    // available at the sampling edge. Mid-run reset replays the retained
    // primary token, which must NOT link across the reset boundary.
    always @(negedge aux_clk or posedge aux_rst) begin
        if(aux_rst) begin
            seen<=0;aux_v<=0;aux_token<=0;delayed_duplicate<=0;
        end else if(delayed_duplicate) begin
            aux_v<=1;delayed_duplicate<=0;
        end else if(serial!=seen) begin
            seen<=serial;aux_token<=latest;
            aux_v<=!drop_target;delayed_duplicate<=duplicate_target && !drop_target;
        end else aux_v<=0;
    end

    // The independent positive-edge observation intentionally sees actual
    // primary handshake wires only after the real intervening falling edge.
    // This creates a unique same-time source/target sample (no duplicate
    // earlier target for that token), independently verified from VCD. This
    // is a fixture for observation, NOT a CDC implementation.
    logic coinc_half_seen=0;
    always @(negedge clk or negedge rst_n)
        if(!rst_n)coinc_half_seen<=0;
        else coinc_half_seen<=req_valid && req_ready;
    assign coinc_v=coinc_rst_n && req_valid && req_ready && coinc_half_seen;
    assign coinc_token=req_data;
endmodule
