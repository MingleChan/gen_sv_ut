// Test copy only. For the repaired version remove the extra increment.
module increment #(parameter STEP=1) (
    input logic clk, rst_n, in_valid,
    input logic [15:0] din,
    output logic [16:0] dout
);
    assign dout = !rst_n || !in_valid ? 0 : din + STEP + (din == 37);
endmodule
