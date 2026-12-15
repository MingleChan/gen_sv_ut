module increment #(parameter W=16) (
    input logic clk, rst_n, in_valid,
    input logic [W-1:0] din,
    output logic [W-1:0] dout
);
    assign dout = in_valid ? din + 1'b1 : '0;
endmodule
