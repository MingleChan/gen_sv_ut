`timescale 1ns/1ps
module svut_quick_top;
    logic clk=0,rst_n=1;
    always #5 clk=~clk;
    longint unsigned tick=0,epoch=1;
    always @(posedge clk)tick<=tick+1;
    logic[3:0] four_state_probe=4'b10xz;
    integer errors=0;
    task automatic issue(input string kind);
        errors=errors+1;
        $display("[FLOW_ISSUE] KIND=%s CYCLE=%0d",kind,tick);
    endtask
    task automatic start_test();
        $display("[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
        if(four_state_probe!==4'b10xz||^four_state_probe!==1'bx)$fatal(1,"four state unavailable");
        $dumpfile("quick.vcd");$dumpvars(0,svut_quick_top);
        #1 rst_n=0;repeat(3)@(negedge clk);#1 rst_n=1;
        @(negedge clk);
    endtask
    task automatic stop_test(input bit ok);
        $display("[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
        if(ok)$display("[TB_TOP] SIMULATION PASS");
        else $display("[TB_TOP] SIMULATION FAIL");
        $finish;
    endtask
    initial begin #100000ns;$fatal(1,"Blueprint watchdog");end

    logic req0=0,req1=0;
    logic[7:0] data0=0,data1=0;
    wire[1:0] grant;
    wire[7:0] data_o;
    blueprint_round_robin_arbiter dut(.clk(clk),.rst_n(rst_n),.req0(req0),.req1(req1),.data0(data0),.data1(data1),.grant(grant),.data_o(data_o));
    bit next_priority=0;
    logic[1:0] expect_grant;
    logic[7:0] expect_data;
    integer ck_grant=0,unk_grant=0,diff_grant=0,ck_data=0,unk_data=0,diff_data=0,collisions=0;
    task automatic sample(input bit a,b,input logic[7:0] da,db);
        req0=a;req1=b;data0=da;data1=db;
        // Independent reference, state advances from independently predicted
        // grant, never from buggy actual physical grant.
        expect_grant=0;expect_data=0;
        if(a&&b)begin collisions=collisions+1;expect_grant=next_priority?2'b10:2'b01;end
        else if(a)expect_grant=2'b01;
        else if(b)expect_grant=2'b10;
        if(expect_grant==2'b01)begin expect_data=da;next_priority=1;end
        else if(expect_grant==2'b10)begin expect_data=db;next_priority=0;end
        @(posedge clk);
        ck_grant=ck_grant+1;
        if(^grant===1'bx)unk_grant=unk_grant+1;
        else if(grant!==expect_grant)diff_grant=diff_grant+1;
        if(expect_grant!=0)begin
            ck_data=ck_data+1;if(^data_o===1'bx)unk_data=unk_data+1;
            else if(data_o!==expect_data)diff_data=diff_data+1;
        end else if(data_o!==0)issue("IDLE_DATA");
        if(grant===2'b11||(grant[0]===1'b1&&!a)||(grant[1]===1'b1&&!b))issue("ARB_GRANT");
        @(negedge clk);
    endtask
    initial begin
        start_test();
sample(1'd0,1'd0,8'd10,8'd170);
sample(1'd1,1'd0,8'd11,8'd171);
sample(1'd0,1'd1,8'd12,8'd172);
sample(1'd1,1'd1,8'd13,8'd173);
sample(1'd1,1'd1,8'd14,8'd174);
sample(1'd1,1'd1,8'd15,8'd175);
sample(1'd1,1'd1,8'd16,8'd176);
sample(1'd0,1'd0,8'd17,8'd177);
sample(1'd0,1'd1,8'd18,8'd178);
sample(1'd1,1'd1,8'd19,8'd179);
sample(1'd1,1'd0,8'd20,8'd180);
sample(1'd1,1'd1,8'd21,8'd181);
sample(1'd1,1'd1,8'd22,8'd182);
sample(1'd1,1'd1,8'd23,8'd183);
sample(1'd0,1'd0,8'd24,8'd184);
sample(1'd1,1'd0,8'd25,8'd185);
req0=0;req1=0;
$display("ARB_BLUEPRINT_TRACE sampled=%0d collisions=%0d granted=%0d",ck_grant,collisions,ck_data);
$display("[SVUT_OBLIGATION_V1] CH=quick BEAT=0 FIELD=grant REQUIRED=%0d CHECKED=%0d MISSED=%0d UNKNOWN=%0d DIFF=%0d UNREACHED=0 WAIVED=0 MASK=3 REASON=-", 16,ck_grant,16-ck_grant,unk_grant,diff_grant);
$display("[SVUT_OBLIGATION_V1] CH=quick BEAT=0 FIELD=data_o REQUIRED=%0d CHECKED=%0d MISSED=%0d UNKNOWN=%0d DIFF=%0d UNREACHED=0 WAIVED=0 MASK=ff REASON=-", 13,ck_data,13-ck_data,unk_data,diff_data);
$display("[SVUT_OBLIGATIONS_END_V1] COUNT=2");
stop_test(errors==0&&ck_grant==16&&ck_data==13&&collisions==8&&unk_grant==0&&diff_grant==0&&unk_data==0&&diff_data==0);
end
endmodule
