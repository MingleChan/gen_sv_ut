// A CSR-controlled payload path and an independent bypass channel.
module control_dual(
    input clk, rst_n, psel, penable, pwrite, pstrb,
    input [2:0] paddr, input [7:0] pwdata,
    output pready, pslverr, output [7:0] prdata, output irq,
    input s_valid, m_ready, input [7:0] s_data,
    output s_ready, m_valid, output [7:0] m_data,
    input s_valid_b, m_ready_b, input [7:0] s_data_b,
    output s_ready_b, m_valid_b, output [7:0] m_data_b
);
    csr_stream payload(clk,rst_n,psel,penable,pwrite,pstrb,paddr,pwdata,
                       pready,pslverr,prdata,irq,s_valid,m_ready,s_data,s_ready,m_valid,m_data);
    rv_slice bypass(clk,rst_n,s_valid_b,m_ready_b,s_data_b,s_ready_b,m_valid_b,m_data_b);
endmodule
