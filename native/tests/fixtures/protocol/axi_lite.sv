module svut_rm(
    input clk, rst_n, awvalid, awready, wvalid, wready, bvalid, bready,
    input arvalid, arready, rvalid, rready,
    input [5:0] awaddr, araddr, input [3:0] wstrb,
    input [31:0] wdata, rdata, input [1:0] bresp, rresp
);
    integer checks=0;
    bit queued, write_due, read_due;
    logic [31:0] words [0:15], expected;
    logic [7:0] bytes_q[$];
    logic [3:0] mask;
    always @(posedge clk) begin
        if (!rst_n) begin
            queued=0;write_due=0;read_due=0;
            bytes_q.delete();
            for(int i=0;i<16;i++) words[i]=0;
        end else begin
            `CHECK(awready,queued)
            `CHECK(wready,!queued && !write_due)
            `CHECK(arready,!read_due)
            `CHECK(bvalid,write_due)
            `CHECK(rvalid,read_due)
            if(wvalid && wready)queued=1;
            if(awvalid && awready)begin queued=0;write_due=1;end
            if(arvalid && arready)read_due=1;
            if(bvalid && bready)write_due=0;
            if(rvalid && rready)read_due=0;
            if (wvalid && wready) begin
                mask=wstrb;
                for(int i=0;i<4;i++) if(wstrb[i]) bytes_q.push_back(wdata[i*8+:8]);
            end
            if (awvalid && awready)
                for(int i=0;i<4;i++) if(mask[i]) words[awaddr[5:2]][i*8+:8]=bytes_q.pop_front();
            if (bvalid && bready) `CHECK(bresp, 2'b0)
            if (arvalid && arready) expected=words[araddr[5:2]];
            if (rvalid && rready) begin
                `CHECK(rresp, 2'b0)
                `CHECK(rdata, expected)
            end
        end
    end
endmodule
