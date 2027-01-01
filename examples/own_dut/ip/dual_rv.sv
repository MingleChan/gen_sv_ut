module svut_rm(
    input clk, rst_n,
    input s_valid, m_ready,
    input [7:0] s_data,
    input s_ready,
    input m_valid,
    input [7:0] m_data,
    input s_valid_b, m_ready_b,
    input [7:0] s_data_b,
    input s_ready_b,
    input m_valid_b,
    input [7:0] m_data_b
);
    integer checks=0;
    logic [7:0] pending[$];
    always @(posedge clk) begin
        if(!rst_n) pending.delete();
        else begin
            `CHECK(s_ready,pending.size()==0 || m_ready)
            `CHECK(m_valid,pending.size()!=0)
            if(m_valid) `CHECK(m_data,pending[0])
            if(m_valid && m_ready) void'(pending.pop_front());
            if(s_valid && s_ready) pending.push_back(s_data);
        end
    end

    logic [7:0] pending_b[$];
    always @(posedge clk) begin
        if(!rst_n) pending_b.delete();
        else begin
            `CHECK(s_ready_b,pending_b.size()==0 || m_ready_b)
            `CHECK(m_valid_b,pending_b.size()!=0)
            if(m_valid_b) `CHECK(m_data_b,pending_b[0])
            if(m_valid_b && m_ready_b) void'(pending_b.pop_front());
            if(s_valid_b && s_ready_b) pending_b.push_back(s_data_b);
        end
    end
endmodule
