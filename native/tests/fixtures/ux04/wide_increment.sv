// Independent UI-accessibility DUT; expected value comes from testbench,
// never read back from this implementation.
module wide_increment(input logic clk, rst_n, in_valid,
    input logic [128:0] din, output logic [128:0] dout, output logic out_valid);
    assign out_valid = in_valid;
    // Deliberate test-controlled failure: expected +1, actual +2.
    assign dout = in_valid ? din + 129'd2 : '0;
endmodule
