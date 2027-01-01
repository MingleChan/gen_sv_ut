module svut_rm(
    input clk, rst_n,
    input psel, penable, pwrite,
    input [1:0] paddr,
    input [7:0] pwdata,
    input pready, pslverr,
    input [7:0] prdata
);
    integer checks=0;
    logic [7:0] regs[0:1];
    bit second;
    always @(posedge clk) begin
        if(!rst_n) begin regs[0]=0;regs[1]=0;second=0;end
        else begin
            `CHECK(pready,psel && penable && second)
            `CHECK(pslverr,pready && paddr>1)
            if(pready && !pslverr) begin
                if(pwrite) regs[paddr[0]]=pwdata;
                else `CHECK(prdata,regs[paddr[0]])
            end
            second=psel && penable && !second;
        end
    end
endmodule
