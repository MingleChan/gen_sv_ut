module svut_rm(
    input clk, rst_n,
    input [1:0] req,
    input ready,
    input [1:0] grant
);
    integer checks=0;
    logic [1:0] locked,last,expected_grant;
    always @(posedge clk) begin
        if(!rst_n) begin locked=0;last=2;end
        else begin
            expected_grant=(locked!=0)?locked:(req==3)?~last:req;
            `CHECK(grant,expected_grant)
            if(ready && expected_grant!=0) last=expected_grant;
            locked=ready?0:expected_grant;
        end
    end
endmodule
