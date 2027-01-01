module bypass_pipe(
    input clk, rst_n,
    input flush, in_valid, out_ready,
    input [7:0] in_data,
    output in_ready, out_valid,
    output [7:0] out_data
);
    // Fall-through buffer. Flush cancels the stored beat and both handshakes.
    reg full;
    reg [7:0] held;
    assign in_ready = !flush && (!full || out_ready);
    assign out_valid = !flush && (full || in_valid);
    assign out_data = full ? held : in_data;
    always @(posedge clk) begin
        if (!rst_n || flush) begin
            full <= 0; held <= 0;
        end else if (in_ready) begin
            full <= in_valid && (full || !out_ready);
            if (in_valid && (full || !out_ready)) held <= in_data;
        end
    end
endmodule
