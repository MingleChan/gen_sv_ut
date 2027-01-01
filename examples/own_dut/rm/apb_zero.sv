module svut_rm(input clk,rst_n,psel,penable,pwrite,pready,pslverr,
    input [1:0] paddr, input [7:0] pwdata,prdata);
  integer checks=0;
  logic [7:0] mirror[0:3];
  always @(posedge clk)
    if(!rst_n) begin for(int k=0;k<4;k++)mirror[k]=0; end
    else if(psel && penable) begin
      `CHECK(pready,1'b1)
      `CHECK(pslverr,1'b0)
      if(pwrite) mirror[paddr]=pwdata;
      else `CHECK(prdata,mirror[paddr])
    end
endmodule
