// Two-slot FIFO with an intentionally conservative full stall.
module fifo(input logic clk, rst_n, push, pop_stall, input logic [7:0] din,
            output logic full, valid, output logic [7:0] dout);
    logic [7:0] data[2];
    logic rd, wr;
    logic [1:0] count;
    assign full = count == 2;
    assign valid = count != 0;
    assign dout = valid ? data[rd] : 0;
    wire put = push && !full;
    wire take = valid && !pop_stall;
    always_ff @(posedge clk or negedge rst_n)
        if (!rst_n) begin
            count <= 0;
            rd <= 0;
            wr <= 0;
        end else begin
            if (put) begin data[wr] <= din; wr <= !wr; end
            if (take) rd <= !rd;
            count <= count + put - take;
        end
endmodule
