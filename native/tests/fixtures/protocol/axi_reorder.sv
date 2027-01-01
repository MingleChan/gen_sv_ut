module svut_rm(
    input clk, rst_n,
    input [1:0] bid, rid, awid, arid, awburst, arburst,
    input [7:0] awlen, arlen,
    input [31:0] awaddr, araddr, rdata,
    input awvalid, awready, arvalid, arready, wvalid, wready, wlast,
    input bvalid, bready, rvalid, rready, rlast
);
    integer checks=0;
    integer aw, w, b, ar, r, wbeat, rbeat;
    function automatic integer length_minus_one(input integer id, kind);
        return kind==2 || id==1 || id==2 ? 7 : 0;
    endfunction
    always @(posedge clk) begin
        if (!rst_n) begin
            aw=0; w=0; b=0; ar=0; r=0; wbeat=0; rbeat=0;
        end else begin
            if (awvalid && awready) begin
                `CHECK(int'(awid), aw)
                `CHECK(int'(awlen), length_minus_one(aw,int'(awburst)))
                `CHECK(int'(awaddr[11:0])+4*(int'(awlen)+1)<=4096, 1'b1)
                aw++;
            end
            if (wvalid && wready) begin
                `CHECK(wlast, wbeat==length_minus_one(w,int'(awburst)))
                if (wlast) begin wbeat=0; w++; end
                else wbeat++;
            end
            if (bvalid && bready) begin
                `CHECK(int'(bid), 3-b)
                b++;
            end
            if (arvalid && arready) begin
                `CHECK(int'(arid), ar)
                `CHECK(int'(arlen), length_minus_one(ar,int'(arburst)))
                `CHECK(int'(araddr[11:0])+4*(int'(arlen)+1)<=4096, 1'b1)
                ar++;
            end
            if (rvalid && rready) begin
                `CHECK(int'(rid), 3-r)
                `CHECK(rlast, rbeat==length_minus_one(3-r,int'(arburst)))
                `CHECK(rdata, (3-r)*256+rbeat)
                if (rlast) begin rbeat=0; r++; end
                else rbeat++;
            end
        end
    end
endmodule
