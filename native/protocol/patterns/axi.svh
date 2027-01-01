    // Each slot owns one ID until B or the last R beat is consumed.
    // AW and W offers progress independently. A slave may reorder different
    // IDs, including interleaving read beats. Never retire by issue order.
    localparam int LANES=$bits(wstrb);
`ifdef SVUT_axi4
    localparam int SLOTS=OUTSTANDING;
`else
    localparam int SLOTS=1;
`endif
    function automatic int length_of(input int k);
`ifdef SVUT_axi4
        if(BURST_KIND==2) return BURST;
        if(IS_RANDOM) return 1+int'(noise(k)%BURST);
        return k%3==0 ? 1 : BURST;
`else
        return 1;
`endif
    endfunction
    function automatic logic [$bits(awaddr)-1:0] location(input int k);
        int bytes_n, offset;
        bytes_n=length_of(k)*LANES;
        offset=(k%3==1) ? 4096-bytes_n : ((k*LANES)%(4096-bytes_n+LANES));
        return $bits(awaddr)'(BASE_ADDR+offset);
    endfunction
    task automatic exercise;
        bit in_use[0:SLOTS-1];
        int due[0:SLOTS-1];
        int aw,wt,wb,wr,ar,rd,cycle_n,age,b_slot,r_slot,gap_a,gap_w,gap_r;
        bit offer_aw,offer_w,offer_ar,accept_b,accept_r,last_r;
        aw=0;wt=0;wb=0;wr=0;ar=0;rd=0;age=0;cycle_n=0;
        gap_a=0;gap_w=0;gap_r=0;
        for(int i=0;i<SLOTS;i++) begin in_use[i]=0; due[i]=0; end
        while(!READ_ONLY && wr<COUNT) begin
            guard(age);
            awvalid=aw<COUNT && !in_use[aw%SLOTS] && gap_a==0;
            awaddr=location(aw);
            // W can lead AW, but cannot overrun the ID allocation window.
            wvalid=wt<COUNT && wt<wr+SLOTS && gap_w==0;
            wdata=$bits(wdata)'(vector_at(wt*BURST+wb));
            wstrb=(wt%4==2 && wb==0)?1:'1;
            bready=downstream_ready(cycle_n);
`ifdef SVUT_axi4
            awid=$bits(awid)'(aw%SLOTS); awlen=8'(length_of(aw)-1);
            awsize=3'($clog2(LANES)); awburst=2'(BURST_KIND);
            wlast=wb==length_of(wt)-1;
`endif
            @(posedge clk);
            if(rvalid) $fatal(1,"premature R response");
            offer_aw=awvalid && awready;
            offer_w=wvalid && wready;
            accept_b=bvalid && bready;
            b_slot=0;
`ifdef SVUT_axi4
            if(bvalid) b_slot=int'(bid);
`endif
            if(bvalid && (b_slot<0 || b_slot>=SLOTS || !in_use[b_slot] || due[b_slot]>=wt))
                $fatal(1,"unexpected or premature B id=%0d",b_slot);
            #1;
            gap_a=gap_a>0?gap_a-1:0;
            gap_w=gap_w>0?gap_w-1:0;
            if(offer_aw) begin
                in_use[aw%SLOTS]=1; due[aw%SLOTS]=aw;
                gap_a=bubbles(aw);aw++;
            end
            if(offer_w) begin
                gap_w=bubbles(wt+wb+1);wb++;
                if(wb==length_of(wt)) begin wt++;wb=0;end
            end
            if(accept_b) begin in_use[b_slot]=0;wr++;end
            age=(offer_aw || offer_w || accept_b)?0:age+1;
            cycle_n++;
        end
        awvalid=0;wvalid=0;bready=1;age=0;
        while(!WRITE_ONLY && rd<COUNT) begin
            guard(age);
            arvalid=ar<COUNT && !in_use[ar%SLOTS] && gap_r==0;
            araddr=location(ar);rready=downstream_ready(cycle_n);
`ifdef SVUT_axi4
            arid=$bits(arid)'(ar%SLOTS);arlen=8'(length_of(ar)-1);
            arsize=3'($clog2(LANES));arburst=2'(BURST_KIND);
`endif
            @(posedge clk);
            if(bvalid) $fatal(1,"extra B response");
            offer_ar=arvalid && arready;accept_r=rvalid && rready;
            r_slot=0;last_r=1;
`ifdef SVUT_axi4
            if(rvalid) begin r_slot=int'(rid);last_r=rlast;end
`endif
            if(rvalid) begin
                if(r_slot<0 || r_slot>=SLOTS || !in_use[r_slot]) $fatal(1,"unexpected R id=%0d",r_slot);
                if(last_r!=(due[r_slot]==1)) $fatal(1,"wrong RLAST id=%0d remaining=%0d",r_slot,due[r_slot]);
            end
            #1;
            gap_r=gap_r>0?gap_r-1:0;
            if(offer_ar) begin
                in_use[ar%SLOTS]=1;due[ar%SLOTS]=length_of(ar);
                gap_r=bubbles(ar);ar++;
            end
            if(accept_r) begin
                due[r_slot]--;
                if(last_r) begin rd++;in_use[r_slot]=0;end
            end
            age=(offer_ar || accept_r)?0:age+1;
            cycle_n++;
        end
        arvalid=0;rready=1;
        repeat(2) begin
            @(posedge clk);if(bvalid||rvalid) $fatal(1,"extra AXI response");#1;
        end
    endtask
