module rv2(input clk, rst_n, s_valid, m_ready, input [7:0] s_data,
           output s_ready, output reg m_valid, output reg [7:0] m_data);
  reg live;
  reg [7:0] saved;
  wire move_out = !m_valid || m_ready;
  assign s_ready = !live || move_out;
  always @(posedge clk) begin
    if(!rst_n) begin live<=0; m_valid<=0; m_data<=0; saved<=0; end
    else begin
      if(move_out) begin m_valid<=live; if(live) m_data<=saved; end
      if(s_ready) begin live<=s_valid; if(s_valid) saved<=s_data; end
    end
  end
endmodule
