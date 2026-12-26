// Static elaboration and standalone scoreboard fixture. No behavioral DUT required.
module field_dut(input logic clk, rst_n, input logic [7:0] data_i,
                 output logic carry_o, output logic [7:0] result_o,
                 output logic [3:0] lanes [1:0][2:3], inout tri pad);
endmodule
