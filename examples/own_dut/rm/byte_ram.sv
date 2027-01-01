module svut_rm(
    input clk, rst_n,
    input [1:0] waddr, raddr, be,
    input [15:0] wdata,
    input re,
    input [15:0] rdata
);
    integer checks=0;
    logic [15:0] mirror[0:3];
    logic [15:0] held,mask;
    always @(posedge clk) begin
        if(!rst_n) held=0;
        else begin
            `CHECK(rdata,held)
            mask={{8{be[1]}},{8{be[0]}}};
            if(re) held=mirror[raddr];
            mirror[waddr]=(mirror[waddr]&~mask)|(wdata&mask);
        end
    end
endmodule
