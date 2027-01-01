module svut_rm(
    input clk,rst_n,
    input [7:0] req,
    input valid,
    input [2:0] index
);
    integer checks=0;
    logic [2:0] chosen;
    always @(posedge clk) if(rst_n) begin
        chosen=0;
        for(int n=0;n<8;n++) if(req[n]) chosen=n[2:0];
        `CHECK(valid,req!=0)
        `CHECK(index,chosen)
    end
endmodule
