// Two-cycle ALU. opcode_i: 0 = ADD, 1 = XOR.
module demo_alu #(parameter W = 16) (
    input  logic clk, rst_n,
    input  logic valid_i, opcode_i,
    input  logic [W-1:0] data_a_i, data_b_i,
    output logic valid_o, carry_o,
    output logic [W-1:0] result_o
);
    logic valid_q;
    logic [W:0] value_q;

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            valid_q <= 0;
            value_q <= '0;
            valid_o <= 0;
            {carry_o, result_o} <= '0;
        end else begin
            valid_q <= valid_i;
            value_q <= opcode_i ? {1'b0, data_a_i ^ data_b_i}
                                : {1'b0, data_a_i} + {1'b0, data_b_i};
            valid_o <= valid_q;
            {carry_o, result_o} <= value_q;
        end
    end
endmodule
