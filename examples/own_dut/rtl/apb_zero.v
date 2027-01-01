module apb_zero(input clk,rst_n,psel,penable,pwrite,
    input [1:0] paddr, input [7:0] pwdata,
    output pready,pslverr,output [7:0] prdata);
  reg [7:0] regs[0:3];
  integer i;
  assign pready=1'b1;
  assign pslverr=1'b0;
  assign prdata=regs[paddr];
  always @(posedge clk) begin
    if(!rst_n) for(i=0;i<4;i=i+1) regs[i]<=0;
    else if(psel && penable && pwrite) regs[paddr]<=pwdata;
  end
endmodule
