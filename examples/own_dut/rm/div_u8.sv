module svut_rm(
    input clk, rst_n,
    input start,
    input [7:0] numerator, denominator,
    input busy, done, div0,
    input [7:0] quotient, remainder
);
    integer checks=0;
    integer clocks;
    logic [7:0] q,r;
    bit finish,zero;
    always @(posedge clk) begin
        if(!rst_n) begin clocks=0;finish=0;zero=0; end
        else begin
            `CHECK({busy,done,div0},{clocks!=0,finish,zero})
            if(finish) begin
                `CHECK(quotient,q)
                `CHECK(remainder,r)
            end
            finish=0;zero=0;
            if(clocks!=0) begin
                clocks--;
                finish=clocks==0;
            end else if(start) begin
                if(denominator==0) begin q=255;r=numerator;finish=1;zero=1;end
                else begin clocks=8;q=numerator/denominator;r=numerator%denominator;end
            end
        end
    end
endmodule
