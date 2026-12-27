`timescale 1ns/1ps
// Verification-only, ordered, one response per request. Capture epoch and
// next_seq with the request at its accepting edge and return them as sideband.
// Tag outputs change in the NBA region. Other counters are testbench state.
module rv_checker #(
    parameter integer WIDTH = 8,
    parameter integer CAPACITY = 64,
    parameter integer MAX_LATENCY = 32
) (
    input wire clk, rst_n,
    input wire req_valid, req_ready,
    input wire [WIDTH-1:0] req_payload, expected_rsp,
    input wire rsp_valid, rsp_ready,
    input wire [WIDTH-1:0] rsp_payload,
    input wire [63:0] rsp_epoch, rsp_seq,
    input wire flush, kill,
    input wire [63:0] kill_epoch, kill_seq,
    output logic [63:0] epoch = 0, next_seq = 0,
    output logic failed = 0
);
    // One scratch entry permits simultaneous pop/push at capacity.
    logic [WIDTH-1:0] expected [0:CAPACITY];
    logic [63:0] ids [0:CAPACITY], started [0:CAPACITY], available [0:CAPACITY];
    bit offered [0:CAPACITY];
    integer pending = 0;
    longint unsigned tick = 0, accepted = 0, checked = 0, cancelled = 0;
    bit in_reset = 0;
    wire req_unstable, rsp_unstable;
    wire cancel_head = flush || (kill && pending != 0 && kill_epoch == epoch && kill_seq == ids[0]);

    rv_stability #(.WIDTH(WIDTH)) req_guard (
        .clk, .rst_n, .cancel(1'b0), .valid(req_valid), .ready(req_ready),
        .payload(req_payload), .violation(req_unstable));
    rv_stability #(.WIDTH(WIDTH+128)) rsp_guard (
        .clk, .rst_n, .cancel(cancel_head), .valid(rsp_valid), .ready(rsp_ready),
        .payload({rsp_epoch, rsp_seq, rsp_payload}), .violation(rsp_unstable));

    initial begin
        if (WIDTH < 1 || CAPACITY < 1 || MAX_LATENCY < 0)
            $fatal(1, "Invalid rv_checker parameters");
    end

    task automatic issue(input string kind, input logic [63:0] seq);
        if (!failed)
            $display("[FLOW_ISSUE] KIND=%s CYCLE=%0d EPOCH=%0d SEQ=%0d", kind, tick, epoch, seq);
        failed = 1;
    endtask

    task automatic erase(input integer index);
        for (integer j = index; j + 1 < pending; j = j + 1) begin
            ids[j] = ids[j+1];
            expected[j] = expected[j+1];
            started[j] = started[j+1];
            offered[j] = offered[j+1];
            available[j] = available[j+1];
        end
        pending = pending - 1;
    endtask

    task automatic cancel_all(input string reason);
        $display("[FLOW_CANCEL] REASON=%s CYCLE=%0d EPOCH=%0d SEQ=- BEFORE=%0d REMOVED=%0d AFTER=0",
                 reason, tick, epoch, pending, pending);
        cancelled = cancelled + pending;
        pending = 0;
    endtask

    task automatic cancel_one;
        integer prior, found;
        if (^kill_epoch === 1'bx || ^kill_seq === 1'bx) issue("UNKNOWN_KILL", kill_seq);
        prior = pending;
        found = -1;
        for (integer i = 0; i < pending; i = i + 1)
            if (kill_epoch == epoch && kill_seq == ids[i]) found = i;
        if (found >= 0) begin
            erase(found);
            cancelled = cancelled + 1;
        end
        $display("[FLOW_CANCEL] REASON=KILL CYCLE=%0d EPOCH=%0d SEQ=%0d BEFORE=%0d REMOVED=%0d AFTER=%0d",
                 tick, kill_epoch, kill_seq, prior, prior-pending, pending);
    endtask

    task automatic response;
        if ((^rsp_epoch === 1'bx) || (^rsp_seq === 1'bx)) issue("UNKNOWN_TAG", rsp_seq);
        else if (rsp_epoch != epoch) issue("STALE", rsp_seq);
        else if (pending == 0) begin
            if (rsp_seq < next_seq) issue("REPLAY", rsp_seq);
            else issue("EXTRA", rsp_seq);
        end else if (rsp_seq < ids[0]) issue("REPLAY", rsp_seq);
        else if (rsp_seq > ids[0]) issue("GAP", ids[0]);
        else begin
            if (!offered[0]) begin
                offered[0] = 1;
                available[0] = tick;
                $display("[FLOW_AVAILABLE] EPOCH=%0d SEQ=%0d CYCLE=%0d", epoch, rsp_seq, tick);
                if (tick - started[0] > MAX_LATENCY) issue("LATE", rsp_seq);
            end
            if (rsp_ready === 1'b1) begin
                if (^rsp_payload === 1'bx || ^expected[0] === 1'bx) issue("UNKNOWN_DATA", rsp_seq);
                else if (rsp_payload !== expected[0]) issue("DATA", rsp_seq);
                checked = checked + 1;
                $display("[FLOW_COMPLETE] EPOCH=%0d SEQ=%0d ACCEPT=%0d AVAILABLE=%0d COMPLETE=%0d",
                         epoch, rsp_seq, started[0], available[0], tick);
                erase(0);
            end
        end
    endtask

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            if (!in_reset) begin
                cancel_all("RESET");
                epoch <= epoch + 1;
                next_seq <= 0;
            end
            in_reset = 1;
        end else begin
            in_reset = 0;
            if (req_unstable) issue("REQ_UNSTABLE", next_seq);
            if (rsp_unstable) issue("RSP_UNSTABLE", rsp_seq);
            if (^({flush, kill, req_valid, rsp_valid}) === 1'bx) issue("UNKNOWN_CONTROL", next_seq);

            // Cancel only previously accepted entries. A new acceptance on the
            // same edge survives, and zero-latency responses are permitted.
            if (flush) cancel_all("FLUSH");
            else if (kill) cancel_one();
            if (req_valid === 1'b1 && req_ready === 1'b1) begin
                ids[pending] = next_seq;
                started[pending] = tick;
                offered[pending] = 0;
                expected[pending] = expected_rsp;
                pending = pending + 1;
                accepted = accepted + 1;
                $display("[FLOW_ACCEPT] EPOCH=%0d SEQ=%0d CYCLE=%0d", epoch, next_seq, tick);
                next_seq <= next_seq + 1;
            end
            if (rsp_valid === 1'b1) response();
            if (pending > CAPACITY) $fatal(1, "rv_checker CAPACITY exceeded");
            // Bound acceptance -> first availability, inclusive. Consumer
            // stalls after a word is offered do not time out that word.
            for (integer i = 0; i < pending; i = i + 1)
                if (!offered[i] && tick - started[i] > MAX_LATENCY) issue("TIMEOUT", ids[i]);
            tick = tick + 1;
        end
    end

    // Call after the last sampling edge (e.g. at negedge clk).
    task automatic finish_check;
        if (pending != 0) issue("MISSING", ids[0]);
        if (checked == 0) issue("UNCHECKED", next_seq);
        if (accepted != checked + cancelled + pending) $fatal(1, "Broken accounting");
        $display("[FLOW_SUMMARY] ACCEPTED=%0d CHECKED=%0d CANCELLED=%0d PENDING=%0d FAILED=%0b",
                 accepted, checked, cancelled, pending, failed);
        if (failed) $fatal(1, "FLOW_REJECT");
    endtask
endmodule
