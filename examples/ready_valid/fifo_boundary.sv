`timescale 1ns/1ps
// Reusable stimulus + independent shift-register model. Connect these ports to
// a FIFO with the same pre-edge handshake and post-edge occupancy contract.
module fifo_boundary #(
    parameter integer WIDTH = 16,
    parameter integer DEPTH = 3,
    parameter bit FULL_BYPASS = 1,
    parameter integer LOW_WATER = DEPTH > 1 ? 1 : 0,
    parameter integer HIGH_WATER = DEPTH > 1 ? DEPTH-1 : 1
) (
    input wire clk,
    output logic rst_n = 1, in_valid = 0, out_ready = 0,
    output logic [WIDTH-1:0] in_data = '0,
    input wire in_ready, out_valid, empty, full, low, high,
    input wire [WIDTH-1:0] out_data,
    input wire [$clog2(DEPTH+1)-1:0] occupancy,
    output logic done = 0
);
    logic [WIDTH-1:0] model [0:DEPTH-1];
    integer count = 0, cycle = 0, writes = 0, reads = 0;
    integer simultaneous = 0, blocked = 0, empty_reads = 0;
    bit [DEPTH:0] levels = '0;

    task automatic mismatch(input string kind);
        $display("[FIFO_ISSUE] KIND=%s CYCLE=%0d EXPECTED_LEVEL=%0d LEVEL=%0d",
                 kind, cycle, count, occupancy);
        $fatal(1, "FIFO_REJECT");
    endtask

    task automatic check_state;
        if (occupancy !== count) mismatch("OCCUPANCY");
        if (empty !== (count == 0)) mismatch("EMPTY");
        if (full !== (count == DEPTH)) mismatch("FULL");
        if (low !== (count <= LOW_WATER)) mismatch("LOW");
        if (high !== (count >= HIGH_WATER)) mismatch("HIGH");
        if (out_valid !== (count != 0)) mismatch("VALID");
        if (count > 0 && out_data !== model[0]) mismatch("DATA");
        levels[count] = 1;
    endtask

    // Calls start and end on falling edges. Predict transfers solely from
    // the requested operations, model count and configured full policy.
    task automatic step(input bit wr, rd);
        bit can_write, take_in, take_out;
        in_valid = wr;
        in_data = writes + 1;
        out_ready = rd;
        @(posedge clk);
        check_state();
        can_write = count < DEPTH || (FULL_BYPASS && rd);
        if (in_ready !== can_write) mismatch("READY");
        take_in = wr && can_write;
        take_out = rd && count > 0;
        if (wr && !take_in) blocked++;
        if (rd && !take_out) empty_reads++;
        if (take_in && take_out) simultaneous++;
        if (take_out) begin
            for (integer i = 1; i < count; i = i + 1) model[i-1] = model[i];
            count--;
            reads++;
        end
        if (take_in) begin
            model[count] = in_data;
            count++;
            writes++;
        end
        @(negedge clk);
        check_state();
        $display("[FIFO_STEP] CYCLE=%0d WRITE=%0b READ=%0b PUSH=%0b POP=%0b LEVEL=%0d LOW=%0b HIGH=%0b",
                 cycle, wr, rd, take_in, take_out, count, low, high);
        cycle++;
    endtask

    initial begin
        #1 rst_n = 0;
        repeat (2) @(negedge clk);
        rst_n = 1;
        step(0, 1);                    // empty read
        step(1, 1);                    // no empty fall-through
        if (DEPTH > 1) step(1, 1);     // exchange below full
        repeat (DEPTH-1) step(1, 0);
        step(1, 0);                    // full, must keep this offer stable
        repeat (2*DEPTH+1) begin
            step(1, 1);                // exchange, or pop and retry unchanged
            if (!FULL_BYPASS) step(1, 0);
        end
        repeat (DEPTH) step(0, 1);
        step(0, 1);
        step(0, 0);
        if (!(&levels) || count != 0 || writes != reads ||
            writes < 3*DEPTH || !blocked || !empty_reads) mismatch("COVERAGE");
        $display("[FIFO_SUMMARY] DEPTH=%0d BYPASS=%0b WRITES=%0d READS=%0d BOTH=%0d BLOCKED=%0d EMPTY_READS=%0d LEVELS=%0h",
                 DEPTH, FULL_BYPASS, writes, reads, simultaneous, blocked, empty_reads, levels);
        done = 1;
    end
endmodule

module fifo_demo #(
    parameter integer WIDTH = 16,
    parameter integer DEPTH = 3,
    parameter bit FULL_BYPASS = 1,
    parameter integer LOW_WATER = DEPTH > 1 ? 1 : 0,
    parameter integer HIGH_WATER = DEPTH > 1 ? DEPTH-1 : 1
);
    logic clk = 0;
    always #5 clk = !clk;
    wire rst_n, in_valid, in_ready, out_valid, out_ready, empty, full, low, high, done;
    wire [WIDTH-1:0] in_data, out_data;
    wire [$clog2(DEPTH+1)-1:0] occupancy;

    rv_fifo #(.WIDTH(WIDTH), .DEPTH(DEPTH), .FULL_BYPASS(FULL_BYPASS),
              .LOW_WATER(LOW_WATER), .HIGH_WATER(HIGH_WATER)) dut (.*);
    fifo_boundary #(.WIDTH(WIDTH), .DEPTH(DEPTH), .FULL_BYPASS(FULL_BYPASS),
                    .LOW_WATER(LOW_WATER), .HIGH_WATER(HIGH_WATER)) test (.*);
    initial begin
        wait (done);
        $finish;
    end
endmodule
