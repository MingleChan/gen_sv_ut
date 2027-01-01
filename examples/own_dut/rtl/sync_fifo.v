module sync_fifo(
    input clk, rst_n,
    input push, pop,
    input [7:0] din,
    output full, empty,
    output [7:0] dout,
    output reg [2:0] level
);
    // Show-ahead FIFO. A simultaneous pop frees a slot even when full.
    reg [7:0] mem [0:3];
    reg [1:0] rd, wr;
    assign empty = level==0;
    assign full = level==4;
    assign dout = empty ? 8'b0 : mem[rd];
    wire take = pop && !empty;
    wire put = push && (!full || take);
    always @(posedge clk) begin
        if (!rst_n) begin
            level <= 0; rd <= 0; wr <= 0;
        end else begin
            if (put) begin
                mem[wr] <= din;
                wr <= wr+1'b1;
            end
            if (take) rd <= rd+1'b1;
            if (put && !take) level <= level+1'b1;
            else if (take && !put) level <= level-1'b1;
        end
    end
endmodule
