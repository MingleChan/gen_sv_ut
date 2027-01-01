module svut_rm(input clk,rst_n,s_valid,s_ready,m_valid,m_ready,input [7:0] s_data,m_data);
  integer checks=0;
  reg [7:0] q[$];
  bit staged, offered;
  always @(posedge clk) begin
    if(!rst_n) begin
      `CHECK(q.size(),0)
      q.delete(); staged=0; offered=0;
    end else begin
      `CHECK(m_valid,offered)
      `CHECK(s_ready,q.size()<2 || m_ready)
      if(!offered || m_ready) offered=staged;
      if(s_ready) staged=s_valid;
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
