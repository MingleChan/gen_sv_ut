`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic s_valid = 0, m_ready = 0;
    logic [7:0] s_data = 0;
    logic s_ready;
    logic m_valid;
    logic [7:0] m_data;
    rv_slice dut (.*);

    logic [7:0] queue[$];
    integer sent=0;
    logic stalled=0;
    initial begin
        reset();
        for (int i=0; i<400; i++) begin
            m_ready = i>=390 || (i%17>5 && i%3!=0);
            s_valid = stalled || (sent<150 && i%5!=4);
            s_data = 8'(sent*73+19);
            #1;
            `CHECK(s_ready, queue.size()==0 || m_ready)
            `CHECK(m_valid, queue.size()!=0)
            if (m_valid) `CHECK(m_data, queue[0])
            if (m_valid && m_ready) void'(queue.pop_front());
            stalled=s_valid && !s_ready;
            if (s_valid && s_ready) begin queue.push_back(s_data); sent++; end
            step();
        end
        `CHECK(queue.size(), 0)
        `CHECK(sent, 150)
        s_valid=1; s_data=255; step(); reset();
        `CHECK({m_valid,m_data}, 9'b0)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module rv_slice_sva(
    input clk, rst_n,
    input s_valid, m_ready,
    input [7:0] s_data,
    input s_ready,
    input m_valid,
    input [7:0] m_data
);
    `NEXT(source_hold, s_valid && !s_ready, s_valid && $stable(s_data))
    `NEXT(hold, m_valid && !m_ready, m_valid && $stable(m_data))
    `NEXT(push, s_valid && s_ready, m_valid && m_data==$past(s_data))
    `BIN(stall, m_valid && !m_ready)
    `BIN(replace, m_valid && m_ready && s_valid)
    `BIN(drain, m_valid && m_ready && !s_valid)
    `BIN(idle, !s_valid && !m_valid)
endmodule
bind rv_slice rv_slice_sva monitor (.*);
`endif
