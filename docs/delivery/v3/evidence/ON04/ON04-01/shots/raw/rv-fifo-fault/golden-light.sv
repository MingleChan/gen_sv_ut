`timescale 1ns/1ps
module svut_quick_top;
logic q_clk='0;
logic q_rst_n=1'b1;
logic q_req_valid='0;
wire q_req_ready;
logic [7:0] q_req_data='0;
wire q_rsp_valid;
logic q_rsp_ready='0;
wire [7:0] q_rsp_data;
always #5 q_clk=~q_clk;
blueprint_rv_fifo dut(.clk(q_clk),.rst_n(q_rst_n),.req_valid(q_req_valid),.req_ready(q_req_ready),.req_data(q_req_data),.rsp_valid(q_rsp_valid),.rsp_ready(q_rsp_ready),.rsp_data(q_rsp_data));
localparam integer N=12; integer cycle=0, errors=0;
logic [3:0] four_state_probe=4'b10xz;
task automatic issue(input string kind); begin errors=errors+1; $display("[FLOW_ISSUE] KIND=%s CYCLE=%0d",kind,cycle); end endtask
localparam integer W=8, CAP=3;
logic [W-1:0] golden[0:N-1],held_data; integer golden_sent=0,golden_popped=0;
integer sent=0,popped=0,checked=0,diff=0,unknown=0,blocked=0,stall=0,simultaneous=0;
logic expected_valid, expected_ready, holding=0, actual_push,actual_pop;
initial begin
$display("[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
if($bits(dut.clk)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=clk"); $fatal(1); end
if($bits(dut.rst_n)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=rst_n"); $fatal(1); end
if($bits(dut.req_valid)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=req_valid"); $fatal(1); end
if($bits(dut.req_ready)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=req_ready"); $fatal(1); end
if($bits(dut.req_data)!=8) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=req_data"); $fatal(1); end
if($bits(dut.rsp_valid)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=rsp_valid"); $fatal(1); end
if($bits(dut.rsp_ready)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=rsp_ready"); $fatal(1); end
if($bits(dut.rsp_data)!=8) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=rsp_data"); $fatal(1); end
if(four_state_probe !== 4'b10xz || four_state_probe === 4'b1000 || ^four_state_probe !== 1'bx) begin $display("[FLOW_ISSUE] KIND=FOUR_STATE_UNAVAILABLE"); $fatal(1); end
$dumpfile("quick.vcd"); $dumpvars(0,svut_quick_top);
#1 q_rst_n=1'b0; repeat(2) @(negedge q_clk); #1; q_rst_n=1'b1;
for(cycle=0;cycle<18;cycle=cycle+1) begin
case(cycle)
0: begin q_req_data=8'd3; q_req_valid=1'd1; q_rsp_ready=1'd0; end
1: begin q_req_data=8'd40; q_req_valid=1'd1; q_rsp_ready=1'd0; end
2: begin q_req_data=8'd77; q_req_valid=1'd1; q_rsp_ready=1'd0; end
3: begin q_req_data=8'd114; q_req_valid=1'd1; q_rsp_ready=1'd0; end
4: begin q_req_data=8'd114; q_req_valid=1'd1; q_rsp_ready=1'd1; end
5: begin q_req_data=8'd151; q_req_valid=1'd1; q_rsp_ready=1'd1; end
6: begin q_req_data=8'd188; q_req_valid=1'd1; q_rsp_ready=1'd1; end
7: begin q_req_data=8'd225; q_req_valid=1'd1; q_rsp_ready=1'd1; end
8: begin q_req_data=8'd6; q_req_valid=1'd1; q_rsp_ready=1'd1; end
9: begin q_req_data=8'd43; q_req_valid=1'd1; q_rsp_ready=1'd1; end
10: begin q_req_data=8'd80; q_req_valid=1'd1; q_rsp_ready=1'd1; end
11: begin q_req_data=8'd117; q_req_valid=1'd1; q_rsp_ready=1'd1; end
12: begin q_req_data=8'd154; q_req_valid=1'd1; q_rsp_ready=1'd1; end
13: begin q_req_data=8'd0; q_req_valid=1'd0; q_rsp_ready=1'd1; end
14: begin q_req_data=8'd0; q_req_valid=1'd0; q_rsp_ready=1'd1; end
15: begin q_req_data=8'd0; q_req_valid=1'd0; q_rsp_ready=1'd1; end
16: begin q_req_data=8'd0; q_req_valid=1'd0; q_rsp_ready=1'd1; end
17: begin q_req_data=8'd0; q_req_valid=1'd0; q_rsp_ready=1'd1; end
default: $fatal(1,"invalid scene cycle"); endcase

@(posedge q_clk);
expected_valid=(golden_sent!=golden_popped);expected_ready=(golden_sent-golden_popped<CAP)||(expected_valid&&q_rsp_ready);
if(q_req_ready!==expected_ready)issue("FIFO_READY_OR_CAPACITY");
if(q_rsp_valid!==expected_valid)issue("FIFO_VALID_OR_EMPTY");
if(holding&&(q_rsp_valid!==1'b1||q_rsp_data!==held_data))issue("FIFO_STALL_UNSTABLE");
holding=(q_rsp_valid===1'b1&&q_rsp_ready===1'b0);if(holding)begin held_data=q_rsp_data;stall=stall+1;end
actual_push=(q_req_valid===1'b1&&q_req_ready===1'b1);actual_pop=(q_rsp_valid===1'b1&&q_rsp_ready===1'b1);
if(q_req_valid===1'b1&&q_req_ready===1'b0)blocked=blocked+1;
if(actual_push)sent=sent+1;if(actual_pop)popped=popped+1;if(actual_push&&actual_pop)simultaneous=simultaneous+1;
if(expected_valid&&q_rsp_ready)begin
if(actual_pop)begin

checked=checked+1;if(^q_rsp_data===1'bx)unknown=unknown+1;
if(q_rsp_data!==golden[golden_popped])diff=diff+1;

end golden_popped=golden_popped+1;end
if(expected_ready&&q_req_valid)begin if(golden_sent>=N)issue("FIFO_EXTRA_EXPECTED");else begin golden[golden_sent]=q_req_data;golden_sent=golden_sent+1;end end
@(negedge q_clk); #1;
end
if(golden_sent!=N||golden_popped!=N||sent!=N||popped!=N)issue("FIFO_MISSING_OR_EXTRA");
if(blocked!=1||stall!=3||simultaneous!=9)issue("FIFO_BOUNDARY_COVERAGE");
$display("[RV_BLUEPRINT_TRACE] accepted=%0d consumed=%0d blocked=%0d stall=%0d simultaneous=%0d rows=%0d",sent,popped,blocked,stall,simultaneous,cycle);
$display("[SVUT_OBLIGATION_V1] CH=quick BEAT=0 FIELD=rsp_data REQUIRED=%0d CHECKED=%0d MISSED=%0d UNKNOWN=%0d DIFF=%0d UNREACHED=0 WAIVED=0 MASK=ff REASON=-", N,checked,N-checked,unknown,diff);
$display("[SVUT_OBLIGATIONS_END_V1] COUNT=1");
$display("[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
if(errors==0&&checked==N&&unknown==0&&diff==0)begin $display("[TB_TOP] SIMULATION PASS"); $finish; end else begin $display("[TB_TOP] SIMULATION FAIL"); $fatal(1,"E04 quick check failed"); end
end
endmodule
