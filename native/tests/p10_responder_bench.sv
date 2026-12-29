`timescale 1ns/1ps
// Independent observed physical stimulus. No DUT or reference model calls
// a responder implementation helper (access, mask, PRNG or collision logic).
module p10_sram_tb;
    parameter int RD=0,WR=0,LAT=1,RESET_MEM=0,INIT_MODE=2,BYTE_ADDR=1;
    logic clk=0,rst=0;
    logic [3:0] aa=0,ba=0;
    logic ar=0,aw=0,br=0,bw=0;
    logic [15:0] ad=0,bd=0;
    logic [1:0] am=3,bm=3;
    wire [15:0] aq,bq;
    string scenario;
    always #5 clk=~clk;
    svut_p10_sram #(.ID("p10_111111111111111111111111"),.DW(16),.AW(4),.MW(2),.DEPTH(5),
        .PORTS(2),.READ_LATENCY(LAT),.MASK_BITS(8),.BYTE_ADDR(BYTE_ADDR!=0),
        .RD_COLLISION(RD),.WR_COLLISION(WR),.INIT_MODE(INIT_MODE),
        .INIT_VALUE(16'h1234),.INIT_IMAGE(80'h00050004000300020001),
        .RESET_MEM(RESET_MEM),.RESET_VALUE(16'hbeef),.TRACE(1)) mem(
        .clk(clk),.rst(rst),.a_address(aa),.a_read(ar),.a_write(aw),.a_wdata(ad),.a_mask(am),.a_rdata(aq),
        .b_address(ba),.b_read(br),.b_write(bw),.b_wdata(bd),.b_mask(bm),.b_rdata(bq));
    function automatic logic[3:0] addr(input int i);return 4'(BYTE_ADDR?2*i:i);endfunction
    task automatic tick();@(posedge clk);@(negedge clk);endtask
    task automatic idle();ar=0;aw=0;br=0;bw=0;tick();endtask
    task automatic observe(input string point_name);
        $display("P10_OBS %s A=%b B=%b",point_name,aq,bq);
    endtask
    task automatic read_pair(input int a,b,input string tag_name);
        aa=addr(a);ba=addr(b);ar=1;br=1;tick();observe(tag_name);ar=0;br=0;
    endtask
    initial begin
        if(!$value$plusargs("CASE=%s",scenario))scenario="storage";
        tick();observe("poweron");rst=1;idle();
        if(scenario=="latency")begin
            aa=addr(1);ar=1;tick();observe("lat1");ar=0;tick();observe("lat2");tick();observe("lat3");
            aa=addr(2);ar=1;tick();ar=0;rst=0;tick();observe("cancel_reset");rst=1;repeat(4)idle();
            observe("no_stale");
            aa=addr(3);ar=1;tick();ar=0;repeat(2)idle();observe("after_reset_read");
        end else if(scenario=="unknown_init")begin
            read_pair(0,4,"initial");
            aa=addr(0);aw=1;ad=16'h7ebb;am=3;tick();aw=0;
            read_pair(0,4,"written");
        end else if(scenario=="file")begin
            read_pair(0,4,"file_words");
        end else if(scenario=="combo")begin
            aa=addr(0);ar=1;#1;observe("comb_before");
            ba=addr(0);bw=1;bd=16'h7788;bm=2;tick();observe("comb_after");bw=0;ar=0;
            read_pair(0,0,"comb_readback");
        end else begin
            read_pair(0,4,"initial");
            aa=addr(0);aw=1;ad=16'haabb;am=1;
            ba=addr(4);bw=1;bd=16'hccdd;bm=2;
            tick();aw=0;bw=0;
            read_pair(0,4,"masked");
            if(scenario=="collision")begin
                read_pair(4,4,"previous");
                aa=addr(0);ar=1;ba=addr(0);bw=1;bd=16'h55ee;bm=2;tick();observe("collision");
                ar=0;bw=0;read_pair(0,0,"collision_back");
            end else if(scenario=="dual"||scenario=="overlap")begin
                aa=addr(0);ba=addr(0);aw=1;bw=1;ad=16'h0011;bd=16'h2200;
                am=1;bm=scenario=="overlap"?1:2;tick();aw=0;bw=0;
                read_pair(0,0,"dual_back");
            end else if(scenario=="bad_address")begin
                aa=4'd10;ar=1;tick();ar=0;
                aa=4'd3;aw=1;am=3;ad=16'hffff;tick();aw=0;
                aa='x;ar=1;tick();ar=0;
                read_pair(0,4,"after_bad_address");
            end else if(scenario=="unknown_mask")begin
                aa=addr(0);aw=1;am=2'bx1;ad=16'hffff;tick();aw=0;
                aa=addr(0);aw=1;am=1;ad=16'hxx77;tick();aw=0;
                read_pair(0,4,"masked_x_inactive");
                aa=addr(0);aw=1;am=1;ad=16'hffxx;tick();aw=0;
                read_pair(0,4,"after_active_x");
            end
            rst=0;tick();observe("reset_out");rst=1;idle();
            read_pair(0,4,"reset_memory");
        end
        idle();$display("P10_FINISH=%0d",mem.finish());$finish;
    end
endmodule

module p10_ack_tb;
    parameter bit PULSE=0;
    logic clk=0,rst=0,req=0,cancel=0;
    wire ack;
    string scenario;
    always #5 clk=~clk;
    svut_p10_req_ack #(.ID("p10_222222222222222222222222"),.PULSE(PULSE),.LATENCY(2),.TIMEOUT(5),.TRACE(1)) ack_dev(.clk(clk),.rst(rst),.req(req),.cancel(cancel),.ack(ack));
    task automatic tick(input string name0);
        @(posedge clk);@(negedge clk);$display("ACK_OBS %s ACK=%b",name0,ack);
    endtask
    task automatic healthy();
        req=1;tick("accept");if(PULSE)req=0;
        tick("scheduled");tick("sampled");req=0;tick("released");
    endtask
    initial begin
        if(!$value$plusargs("CASE=%s",scenario))scenario="healthy";
        tick("reset");rst=1;tick("idle");
        if(scenario=="early_drop")begin req=1;tick("broken_start");req=0;tick("broken_drop");end
        if(scenario=="repeat")begin req=1;tick("pulse_start");tick("pulse_repeat");req=0;tick("pulse_ack");tick("pulse_idle");end
        if(scenario=="release_timeout")begin req=1;repeat(11)tick("stuck");req=0;tick("unblock");end
        if(scenario=="response_timeout")begin force ack_dev.ack=0;req=1;repeat(7)tick("mutated_ack");req=0;release ack_dev.ack;tick("unblock");end
        if(scenario=="cancel")begin req=1;tick("pending");cancel=1;req=0;tick("cancelled");cancel=0;repeat(5)tick("no_stale");end
        if(scenario=="reset_pending")begin req=1;tick("pending");rst=0;req=0;tick("reset2");rst=1;repeat(5)tick("no_stale");end
        if(scenario=="unknown")begin req=1'bx;tick("unknown_req");req=0;tick("recover");end
        healthy();$display("P10_FINISH=%0d",ack_dev.finish());$finish;
    end
endmodule

module p10_sink_tb;
    parameter logic [63:0] SEED=64'd0;
    parameter int PROB=500000,MAX_STALL=3;
    logic clk=0,rst=0,valid=0;
    logic[7:0] payload=0;
    wire ready;
    string scenario;
    bit sampled;
    int n=0;
    always #5 clk=~clk;
    svut_p10_sink #(.ID("p10_333333333333333333333333"),.DW(8),.SEED(SEED),.STALL_PPM(PROB),
        .MAX_STALL(MAX_STALL),.TRACE(1)) sink(.clk(clk),.rst(rst),.valid(valid),.payload(payload),.ready(ready));
    task automatic step();
        @(posedge clk);
        sampled=ready===1'b1;
        if($test$plusargs("NOISE"))begin int a;a=$urandom;end
        if(rst===1'b1)begin n++;$display("SINK_OBS %0d V=%b R=%b D=%b",n,valid,ready,payload);end
        @(negedge clk);
    endtask
    initial begin
        if(!$value$plusargs("CASE=%s",scenario))scenario="healthy";
        step();rst=1;
        // Random noise is unrelated to the stub's independent 64-bit seed.
        if($test$plusargs("NOISE"))begin int a;a=$urandom;end
        step();
        if(scenario=="data_mutant"||scenario=="valid_mutant"||scenario=="reset_pending")begin
            valid=1;payload=8'h26;
            sampled=1;for(int i=0;i<8&&sampled;i++)step();
            if(scenario=="data_mutant")payload=8'h27;
            if(scenario=="valid_mutant")valid=0;
            if(scenario=="reset_pending")begin rst=0;valid=0;step();rst=1;end
            step();
            if(valid)begin
                for(int i=0;i<8&&!sampled;i++)step();
                valid=0;step();
            end
        end
        for(int i=0;i<6;i++)begin
            valid=1;payload=8'(i+40);
            sampled=0;for(int tries=0;tries<20&&!sampled;tries++)step();
            if(!sampled)$fatal(1,"No progress");
        end
        valid=0;step();$display("P10_FINISH=%0d",sink.finish());$finish;
    end
endmodule
