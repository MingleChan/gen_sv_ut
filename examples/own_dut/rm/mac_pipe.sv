module svut_rm(
    input clk, rst_n,
    input valid,
    input [3:0] a, b,
    input [7:0] addend,
    input out_valid,
    input [8:0] result
);
    integer checks=0;
    logic [1:0] due;
    integer pipe[0:1];
    always @(posedge clk) begin
        if(!rst_n) due=0;
        else begin
            `CHECK(out_valid,due[1])
            if(due[1]) `CHECK(result,pipe[1][8:0])
            pipe[1]=pipe[0];pipe[0]=int'(a)*int'(b)+int'(addend);
            due={due[0],valid};
        end
    end
endmodule
