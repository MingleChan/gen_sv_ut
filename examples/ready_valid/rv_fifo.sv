`timescale 1ns/1ps
// Single clock, registered storage, no empty fall-through. FULL_BYPASS
// permits a write on the same edge as a read from an already full FIFO.
module rv_fifo #(
    parameter integer WIDTH = 8,
    parameter integer DEPTH = 3,
    parameter bit FULL_BYPASS = 1,
    parameter integer LOW_WATER = DEPTH > 1 ? 1 : 0,
    parameter integer HIGH_WATER = DEPTH > 1 ? DEPTH-1 : 1
) (
    input wire clk, rst_n,
    input wire in_valid,
    output wire in_ready,
    input wire [WIDTH-1:0] in_data,
    output wire out_valid,
    input wire out_ready,
    output wire [WIDTH-1:0] out_data,
    output wire empty, full, low, high,
    output logic [$clog2(DEPTH+1)-1:0] occupancy
);
    localparam integer PTR_W = DEPTH > 1 ? $clog2(DEPTH) : 1;
    logic [PTR_W-1:0] rd_ptr, wr_ptr;
    logic [WIDTH-1:0] mem [0:DEPTH-1];

    initial begin
        if (WIDTH < 1 || DEPTH < 1 || LOW_WATER < 0 ||
            LOW_WATER > HIGH_WATER || HIGH_WATER > DEPTH)
            $fatal(1, "Invalid FIFO parameters");
    end

    assign empty = occupancy == 0;
    assign full = occupancy == DEPTH;
    assign low = occupancy <= LOW_WATER;
    assign high = occupancy >= HIGH_WATER;
    assign out_valid = rst_n && !empty;
    assign out_data = mem[rd_ptr];
    assign in_ready = rst_n && (!full || (FULL_BYPASS && out_ready && out_valid));
    wire push = in_valid && in_ready;
    wire pop = out_valid && out_ready;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            rd_ptr <= 0;
            wr_ptr <= 0;
            occupancy <= 0;
        end else begin
            if (push) begin
                mem[wr_ptr] <= in_data;
                wr_ptr <= wr_ptr == DEPTH-1 ? 0 : wr_ptr + 1'b1;
            end
            if (pop) rd_ptr <= rd_ptr == DEPTH-1 ? 0 : rd_ptr + 1'b1;
            case ({push, pop})
                2'b10: occupancy <= occupancy + 1'b1;
                2'b01: occupancy <= occupancy - 1'b1;
                default: occupancy <= occupancy;
            endcase
        end
    end
endmodule
