module rr_arbiter(
    input clk, rst_n,
    input [1:0] req,
    input ready,
    output reg [1:0] grant
);
    // Hold the winning requester through a stall. Requesters retain req.
    reg [1:0] locked;
    reg turn;
    always @* begin
        if (locked!=0) grant = locked;
        else if (req==3) grant = turn ? 2'b10 : 2'b01;
        else grant = req;
    end
    always @(posedge clk) begin
        if (!rst_n) begin
            locked <= 0; turn <= 0;
        end else if (!ready) locked <= grant;
        else begin
            locked <= 0;
            if (grant!=0) turn <= grant[0];
        end
    end
endmodule
