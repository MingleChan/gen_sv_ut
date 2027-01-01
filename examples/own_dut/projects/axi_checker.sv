module svut_rm(
    input clk, rst_n, awvalid, wvalid, bready, arvalid, rready,
    input [3:0] awaddr, araddr, wstrb,
    input [31:0] wdata,
    input awready, wready, arready, bvalid, rvalid,
    input [1:0] bresp, rresp, input [31:0] rdata,
    input s_valid, s_ready, m_valid, m_ready,
    input [7:0] s_data, m_data
);
    integer checks=0;
    bit have_data, due_b, due_r;
    logic [31:0] mask, next_value;
    logic [1:0] write_code, read_code;
    logic [7:0] queue[$];
    always @(posedge clk)
        if(!rst_n) begin
            mask=0; have_data=0; due_b=0; due_r=0; queue.delete();
        end else begin
            `CHECK(wready,!have_data && !due_b)
            `CHECK(awready,have_data)
            `CHECK(arready,!due_r)
            `CHECK(bvalid,due_b)
            `CHECK(rvalid,due_r)
            if(bvalid && bready) begin
                `CHECK(bresp,write_code)
                due_b=0;
            end
            if(rvalid && rready) begin
                `CHECK(rresp,read_code)
                `CHECK(rdata,read_code==0?mask:32'b0)
                due_r=0;
            end
            if(wvalid && wready) begin
                have_data=1; next_value=mask;
                for(int k=0;k<4;k++) if(wstrb[k]) next_value[k*8+:8]=wdata[k*8+:8];
            end
            if(awvalid && awready) begin
                have_data=0; due_b=1; write_code=awaddr>=8?3:0;
                if(write_code==0) mask=next_value;
            end
            if(arvalid && arready) begin due_r=1; read_code=araddr>=8?3:0; end
            `CHECK(m_valid,queue.size()!=0)
            `CHECK(s_ready,queue.size()==0 || m_ready)
            if(m_valid) begin
                `CHECK(m_data,queue[0])
                if(m_ready) queue.delete();
            end
            if(s_valid && s_ready) queue.push_back(s_data ^ mask[7:0]);
        end
endmodule
