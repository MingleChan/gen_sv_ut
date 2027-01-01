`timescale 1ns/1ps
`include "common.svh"

module tb;
    `FIXTURE
    logic s_valid = 0, s_last = 0, m_ready = 0;
    logic [7:0] s_data = 0;
    logic s_ready;
    logic m_valid, m_last;
    logic [1:0] m_keep;
    logic [15:0] m_data;
    axis_pack dut (.*);

    logic [7:0] bytes_q[$];
    logic [18:0] words[$];
    integer frame=1, pos=0, sent=0, received=0;
    logic blocked=0;
    initial begin
        reset();
        for (int i=0; i<600; i++) begin
            m_ready = i%7>=3;
            s_valid = frame<=24 && (blocked || i%9!=0);
            s_last = pos==frame%7;
            s_data = 8'(sent*101+255);
            #1;
            `CHECK(m_valid, words.size()!=0)
            `CHECK(s_ready, words.size()==0 || m_ready)
            if (m_valid) begin
                `CHECK({m_last,m_keep,m_data}, words[0])
                if (m_ready) begin
                    if (m_last) received++;
                    void'(words.pop_front());
                end
            end
            blocked=s_valid && !s_ready;
            if (s_valid && s_ready) begin
                bytes_q.push_back(s_data);
                sent++;
                if (bytes_q.size()==2) begin
                    words.push_back({s_last,2'b11,bytes_q[1],bytes_q[0]});
                    bytes_q.delete();
                end else if (s_last) begin
                    words.push_back({1'b1,2'b01,8'b0,bytes_q[0]});
                    bytes_q.delete();
                end
                if (s_last) begin frame++; pos=0; end
                else pos++;
            end
            step();
        end
        `CHECK(received, 24)
        `CHECK(words.size()+bytes_q.size(), 0)
        s_valid=1; s_last=0; step(); reset();
        `CHECK(m_valid, 1'b0)
        `DONE
    end
endmodule

`ifndef RM_ONLY
module axis_pack_sva(
    input clk, rst_n,
    input s_valid, s_last, m_ready,
    input [7:0] s_data,
    input s_ready,
    input m_valid, m_last,
    input [1:0] m_keep,
    input [15:0] m_data
);
    `NEXT(hold, m_valid && !m_ready, m_valid && $stable({m_last,m_keep,m_data}))
    `SAME(keep, m_valid, m_keep==3 || (m_keep==1 && m_last))
    `NEXT(source_hold, s_valid && !s_ready, s_valid && $stable({s_data,s_last}))
    `BIN(odd, m_valid && m_ready && m_keep==1)
    `BIN(even, m_valid && m_ready && m_keep==3 && m_last)
    `BIN(body, m_valid && !m_last)
    `BIN(tail_hold, m_valid && m_last && !m_ready)
    `BIN(turnaround, s_valid && s_ready && m_valid)
endmodule
bind axis_pack axis_pack_sva monitor (.*);
`endif
