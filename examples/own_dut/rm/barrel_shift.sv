module svut_rm(
    input clk,rst_n,
    input [7:0] data,
    input [2:0] amount,
    input [1:0] mode,
    input [7:0] y
);
    integer checks=0;
    logic [7:0] expected_word;
    always @(posedge clk) if(rst_n) begin
        expected_word=data;
        repeat(int'(amount)) case(mode)
            0: expected_word={expected_word[6:0],1'b0};
            1: expected_word={1'b0,expected_word[7:1]};
            2: expected_word={expected_word[7],expected_word[7:1]};
            3: expected_word={expected_word[0],expected_word[7:1]};
        endcase
        `CHECK(y,expected_word)
    end
endmodule
