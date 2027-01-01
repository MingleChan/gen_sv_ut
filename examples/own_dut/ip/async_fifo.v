// Four-entry dual-clock FIFO with two-stage Gray pointer synchronizers.
module async_fifo(
    input wclk, rclk, rst_n, push, pop,
    input [7:0] din,
    output full, empty,
    output [7:0] dout
);
    reg [2:0] wptr, rptr, wgray, rgray;
    reg [2:0] read_sync1, read_sync2, write_sync1, write_sync2;
    reg [7:0] mem [0:3];
    wire [2:0] wnext = wptr + 3'd1;
    wire [2:0] rnext = rptr + 3'd1;
    assign full = wgray == {~read_sync2[2:1],read_sync2[0]};
    assign empty = rgray == write_sync2;
    assign dout = mem[rptr[1:0]];

    always @(posedge wclk) begin
        if (!rst_n) begin
            wptr <= 0;
            wgray <= 0;
            read_sync1 <= 0;
            read_sync2 <= 0;
        end else begin
            read_sync1 <= rgray;
            read_sync2 <= read_sync1;
            if (push && !full) begin
                mem[wptr[1:0]] <= din;
                wptr <= wnext;
                wgray <= wnext ^ (wnext >> 1);
            end
        end
    end

    always @(posedge rclk) begin
        if (!rst_n) begin
            rptr <= 0;
            rgray <= 0;
            write_sync1 <= 0;
            write_sync2 <= 0;
        end else begin
            write_sync1 <= wgray;
            write_sync2 <= write_sync1;
            if (pop && !empty) begin
                rptr <= rnext;
                rgray <= rnext ^ (rnext >> 1);
            end
        end
    end
endmodule
