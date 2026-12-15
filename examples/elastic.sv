module elastic #(parameter W=16) (
    input logic clk, rst_n, in_valid, out_ready,
    input logic [W-1:0] din,
    output logic in_ready, out_valid,
    output logic [W-1:0] dout
);
    assign in_ready = !out_valid || out_ready;
    always_ff @(posedge clk or negedge rst_n)
        if (!rst_n) begin
            out_valid <= 0;
            dout <= 0;
        end else if (in_ready) begin
            out_valid <= in_valid;
            if (in_valid) dout <= din + 1'b1;
        end
endmodule
