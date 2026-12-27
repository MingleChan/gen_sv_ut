`timescale 1ns/1ps
// Executable example: ordered echo through real FIFO storage. The wrapper
// carries verification tags in the same FIFO word as the user's payload.
module rv_demo #(
    parameter integer WIDTH = 16,
    parameter integer DEPTH = 3,
    parameter integer COUNT = 64,
    parameter bit FULL_BYPASS = 1
);
    logic clk = 0, rst_n = 1, rsp_ready = 0;
    always #5 clk = !clk;
    wire req_valid, req_ready, rsp_valid, failed;
    wire [WIDTH-1:0] req_payload, rsp_payload;
    wire [63:0] epoch, next_seq, rsp_epoch, rsp_seq;
    logic [31:0] state;
    bit accepted;

    rv_driver #(.WIDTH(WIDTH)) source (.clk, .rst_n, .ready(req_ready),
        .valid(req_valid), .payload(req_payload));
    rv_fifo #(.WIDTH(WIDTH+128), .DEPTH(DEPTH), .FULL_BYPASS(FULL_BYPASS)) fifo (
        .clk, .rst_n, .in_valid(req_valid), .in_ready(req_ready),
        .in_data({epoch, next_seq, req_payload}), .out_valid(rsp_valid),
        .out_ready(rsp_ready), .out_data({rsp_epoch, rsp_seq, rsp_payload}),
        .empty(), .full(), .low(), .high(), .occupancy());
    rv_checker #(.WIDTH(WIDTH), .CAPACITY(DEPTH), .MAX_LATENCY(40*DEPTH)) check_i (
        .clk, .rst_n, .req_valid, .req_ready, .req_payload, .expected_rsp(req_payload),
        .rsp_valid, .rsp_ready, .rsp_payload, .rsp_epoch, .rsp_seq,
        .flush(1'b0), .kill(1'b0), .kill_epoch(64'd0), .kill_seq(64'd0),
        .epoch, .next_seq, .failed);

    // A reproducible nonzero LFSR stream drives downstream backpressure.
    always @(negedge clk) begin
        state = {state[30:0], state[31] ^ state[21] ^ state[1] ^ state[0]};
        rsp_ready = state[0];
    end

    initial begin
        if (!$value$plusargs("SEED=%d", state)) state = 32'h19660d;
        if (!state || COUNT < 1) $fatal(1, "Use nonzero SEED and positive COUNT");
        #1 rst_n = 0;
        repeat (2) @(negedge clk);
        rst_n = 1;
        for (integer n = 0; n < COUNT; n = n + 1) begin
            source.send(n, accepted);
            if (!accepted) $fatal(1, "Unexpected request abort");
        end
        @(negedge clk);
        while (check_i.pending) @(negedge clk);
        repeat (2) @(negedge clk);
        check_i.finish_check();
        if (check_i.checked != COUNT) $fatal(1, "Incorrect transfer count");
        $finish;
    end

    initial begin
        repeat (40*(COUNT+DEPTH+1)) @(posedge clk);
        $fatal(1, "Demo watchdog");
    end
endmodule
