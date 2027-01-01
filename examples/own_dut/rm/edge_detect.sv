module svut_rm(
    input clk, rst_n,
    input pin,
    input rise, fall,
    input sampled
);
    integer checks=0;
    logic [2:0] taps;
    always @(posedge clk) begin
        if(!rst_n) taps=0;
        else begin
            `CHECK(sampled,taps[1])
            `CHECK(rise,taps[2:1]==2'b01)
            `CHECK(fall,taps[2:1]==2'b10)
            taps={taps[1:0],pin};
        end
    end
endmodule
