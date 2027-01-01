module svut_rm(input clk,rst_n,s_valid,s_ready,m_valid,m_ready,input [7:0] s_data,m_data);
  integer checks=0;
  reg [7:0] q[$];
  always @(posedge clk) begin
    if(!rst_n) begin
      `CHECK(q.size(),0)
      q.delete();
    end else begin
      if(m_valid) begin
        `CHECK(q.size()>0,1'b1)
        `CHECK(m_data,q[0])
        if(m_ready) void'(q.pop_front());
      end
      if(s_valid && s_ready) q.push_back(s_data);
      `CHECK(q.size()<=2,1'b1)
    end
  end
endmodule
