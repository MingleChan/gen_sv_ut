module edge_detect(
    input clk, rst_n,
    input pin,
    output rise, fall,
    output reg sampled
);
    // A two-register synchronizer followed by one-cycle edge indicators.
    reg meta, previous;
    always @(posedge clk) begin
        if (!rst_n) begin
            meta <= 0; sampled <= 0; previous <= 0;
        end else begin
            meta <= pin; sampled <= meta; previous <= sampled;
        end
    end
    assign rise = sampled && !previous;
    assign fall = !sampled && previous;
endmodule
