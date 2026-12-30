`timescale 1ns/1ps
module svut_quick_top;
logic q_clk='0;
logic q_rst_n=1'b1;
logic q_in_valid='0;
logic [12:0] q_a='0;
logic [12:0] q_b='0;
wire q_out_valid;
wire [12:0] q_result;
always #5 q_clk=~q_clk;
sat_add13 dut(.clk(q_clk),.rst_n(q_rst_n),.in_valid(q_in_valid),.a(q_a),.b(q_b),.out_valid(q_out_valid),.result(q_result));
localparam integer N=12; integer cycle=0, errors=0;
logic [3:0] four_state_probe=4'b10xz;
task automatic issue(input string kind); begin errors=errors+1; $display("[FLOW_ISSUE] KIND=%s CYCLE=%0d",kind,cycle); end endtask
initial begin
$display("[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
if($bits(dut.clk)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=clk"); $fatal(1); end
if($bits(dut.rst_n)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=rst_n"); $fatal(1); end
if($bits(dut.in_valid)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=in_valid"); $fatal(1); end
if($bits(dut.a)!=13) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=a"); $fatal(1); end
if($bits(dut.b)!=13) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=b"); $fatal(1); end
if($bits(dut.out_valid)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=out_valid"); $fatal(1); end
if($bits(dut.result)!=13) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=result"); $fatal(1); end
if(four_state_probe !== 4'b10xz || four_state_probe === 4'b1000 || ^four_state_probe !== 1'bx) begin $display("[FLOW_ISSUE] KIND=FOUR_STATE_UNAVAILABLE"); $fatal(1); end
$dumpfile("quick.vcd"); $dumpvars(0,svut_quick_top);
#1 q_rst_n=1'b0; repeat(2) @(negedge q_clk); #1; q_rst_n=1'b1;
begin : table_case
integer checked_count, table_seed, event_seq;
string table_run, check_result;
integer diff_result, unknown_result;
if (!$value$plusargs("SVUT_TABLE_SEED=%d",table_seed) || table_seed!==1 ||
    !$value$plusargs("SVUT_TABLE_RUN=%s",table_run)) $fatal(1,"missing table identity");
$display("[SVUT_TABLE_V1] SEED=%0d RUN=%s",table_seed,table_run);
$display("[SVUT_EVENTS_BEGIN_V2]");
event_seq=0; checked_count=0;
diff_result=0; unknown_result=0;
for(cycle=0;cycle<8;cycle=cycle+1) begin
case (cycle)
0: begin
q_in_valid=1'h1;
q_a=13'h0001;
q_b=13'h0002;
end
1: begin
q_in_valid=1'h1;
q_a=13'h0fff;
q_b=13'h0001;
end
2: begin
q_in_valid=1'h1;
q_a=13'h1000;
q_b=13'h1fff;
end
3: begin
q_in_valid=1'h1;
q_a=13'h1ffd;
q_b=13'h0002;
end
default: q_in_valid=0;
endcase
@(posedge q_clk); #1;
event_seq=event_seq+1; $display("[SVUT_EVENT_V2] {\"schema\":\"svut.event.v2\",\"run_id\":\"%s\",\"task_id\":\"table_1\",\"event_seq\":%0d,\"domain\":\"clk\",\"epoch\":0,\"tick\":%0d,\"sim_time_fs\":\"%0d\",\"sample_region\":\"edge_plus_1ns\",\"channel\":\"quick\",\"input_seq\":null,\"beat\":0,\"event\":\"SAMPLE\",\"field\":\"out_valid\",\"width\":1,\"expected\":null,\"actual\":\"%b\",\"compare_mask\":null,\"result\":\"NONE\"}",table_run,event_seq,cycle,$time*64'd1000000,q_out_valid);
case (cycle)
2: begin
if (q_out_valid!==1'b1) begin
$display("[SVUT_ISSUE_V1] KIND=MISSING CH=quick TXN=1 CYCLE=2 FIELD=out_valid EXP=1 ACT=%h",q_out_valid); errors=errors+1;
end else begin
checked_count=checked_count+1;
check_result="MATCH"; if (^(q_result & 13'h0fff)===1'bx) begin check_result="UNKNOWN"; unknown_result=unknown_result+1; errors=errors+1;
$display("[SVUT_ISSUE_V1] KIND=UNKNOWN CH=quick TXN=1 CYCLE=2 FIELD=result EXP=0003 ACT=%h",q_result); end
else if (((q_result ^ 13'h0003) & 13'h0fff)!=='0) begin check_result="DIFF"; diff_result=diff_result+1; errors=errors+1;
$display("[SVUT_ISSUE_V1] KIND=DIFF CH=quick TXN=1 CYCLE=2 FIELD=result EXP=0003 ACT=%h",q_result); end
event_seq=event_seq+1; $display("[SVUT_EVENT_V2] {\"schema\":\"svut.event.v2\",\"run_id\":\"%s\",\"task_id\":\"table_1\",\"event_seq\":%0d,\"domain\":\"clk\",\"epoch\":0,\"tick\":%0d,\"sim_time_fs\":\"%0d\",\"sample_region\":\"edge_plus_1ns\",\"channel\":\"quick\",\"input_seq\":1,\"beat\":0,\"event\":\"COMPARE\",\"field\":\"result\",\"width\":13,\"expected\":\"%b\",\"actual\":\"%b\",\"compare_mask\":\"%b\",\"result\":\"%s\"}",table_run,event_seq,cycle,$time*64'd1000000,13'h0003,q_result,13'h0fff,check_result);
end end
3: begin
if (q_out_valid!==1'b1) begin
$display("[SVUT_ISSUE_V1] KIND=MISSING CH=quick TXN=2 CYCLE=3 FIELD=out_valid EXP=1 ACT=%h",q_out_valid); errors=errors+1;
end else begin
checked_count=checked_count+1;
check_result="MATCH"; if (^(q_result & 13'h0fff)===1'bx) begin check_result="UNKNOWN"; unknown_result=unknown_result+1; errors=errors+1;
$display("[SVUT_ISSUE_V1] KIND=UNKNOWN CH=quick TXN=2 CYCLE=3 FIELD=result EXP=0fff ACT=%h",q_result); end
else if (((q_result ^ 13'h0fff) & 13'h0fff)!=='0) begin check_result="DIFF"; diff_result=diff_result+1; errors=errors+1;
$display("[SVUT_ISSUE_V1] KIND=DIFF CH=quick TXN=2 CYCLE=3 FIELD=result EXP=0fff ACT=%h",q_result); end
event_seq=event_seq+1; $display("[SVUT_EVENT_V2] {\"schema\":\"svut.event.v2\",\"run_id\":\"%s\",\"task_id\":\"table_1\",\"event_seq\":%0d,\"domain\":\"clk\",\"epoch\":0,\"tick\":%0d,\"sim_time_fs\":\"%0d\",\"sample_region\":\"edge_plus_1ns\",\"channel\":\"quick\",\"input_seq\":2,\"beat\":0,\"event\":\"COMPARE\",\"field\":\"result\",\"width\":13,\"expected\":\"%b\",\"actual\":\"%b\",\"compare_mask\":\"%b\",\"result\":\"%s\"}",table_run,event_seq,cycle,$time*64'd1000000,13'h0fff,q_result,13'h0fff,check_result);
end end
4: begin
if (q_out_valid!==1'b1) begin
$display("[SVUT_ISSUE_V1] KIND=MISSING CH=quick TXN=3 CYCLE=4 FIELD=out_valid EXP=1 ACT=%h",q_out_valid); errors=errors+1;
end else begin
checked_count=checked_count+1;
check_result="MATCH"; if (^(q_result & 13'h0fff)===1'bx) begin check_result="UNKNOWN"; unknown_result=unknown_result+1; errors=errors+1;
$display("[SVUT_ISSUE_V1] KIND=UNKNOWN CH=quick TXN=3 CYCLE=4 FIELD=result EXP=1000 ACT=%h",q_result); end
else if (((q_result ^ 13'h1000) & 13'h0fff)!=='0) begin check_result="DIFF"; diff_result=diff_result+1; errors=errors+1;
$display("[SVUT_ISSUE_V1] KIND=DIFF CH=quick TXN=3 CYCLE=4 FIELD=result EXP=1000 ACT=%h",q_result); end
event_seq=event_seq+1; $display("[SVUT_EVENT_V2] {\"schema\":\"svut.event.v2\",\"run_id\":\"%s\",\"task_id\":\"table_1\",\"event_seq\":%0d,\"domain\":\"clk\",\"epoch\":0,\"tick\":%0d,\"sim_time_fs\":\"%0d\",\"sample_region\":\"edge_plus_1ns\",\"channel\":\"quick\",\"input_seq\":3,\"beat\":0,\"event\":\"COMPARE\",\"field\":\"result\",\"width\":13,\"expected\":\"%b\",\"actual\":\"%b\",\"compare_mask\":\"%b\",\"result\":\"%s\"}",table_run,event_seq,cycle,$time*64'd1000000,13'h1000,q_result,13'h0fff,check_result);
end end
5: begin
if (q_out_valid!==1'b1) begin
$display("[SVUT_ISSUE_V1] KIND=MISSING CH=quick TXN=4 CYCLE=5 FIELD=out_valid EXP=1 ACT=%h",q_out_valid); errors=errors+1;
end else begin
checked_count=checked_count+1;
check_result="MATCH"; if (^(q_result & 13'h0fff)===1'bx) begin check_result="UNKNOWN"; unknown_result=unknown_result+1; errors=errors+1;
$display("[SVUT_ISSUE_V1] KIND=UNKNOWN CH=quick TXN=4 CYCLE=5 FIELD=result EXP=1fff ACT=%h",q_result); end
else if (((q_result ^ 13'h1fff) & 13'h0fff)!=='0) begin check_result="DIFF"; diff_result=diff_result+1; errors=errors+1;
$display("[SVUT_ISSUE_V1] KIND=DIFF CH=quick TXN=4 CYCLE=5 FIELD=result EXP=1fff ACT=%h",q_result); end
event_seq=event_seq+1; $display("[SVUT_EVENT_V2] {\"schema\":\"svut.event.v2\",\"run_id\":\"%s\",\"task_id\":\"table_1\",\"event_seq\":%0d,\"domain\":\"clk\",\"epoch\":0,\"tick\":%0d,\"sim_time_fs\":\"%0d\",\"sample_region\":\"edge_plus_1ns\",\"channel\":\"quick\",\"input_seq\":4,\"beat\":0,\"event\":\"COMPARE\",\"field\":\"result\",\"width\":13,\"expected\":\"%b\",\"actual\":\"%b\",\"compare_mask\":\"%b\",\"result\":\"%s\"}",table_run,event_seq,cycle,$time*64'd1000000,13'h1fff,q_result,13'h0fff,check_result);
end end
default: if(q_out_valid!==1'b0) begin errors=errors+1;
$display("[SVUT_ISSUE_V1] KIND=EXTRA CH=quick TXN=- CYCLE=%0d FIELD=out_valid EXP=0 ACT=%h",cycle,q_out_valid); end
endcase
@(negedge q_clk); #1;
end
$display("[SVUT_EVENTS_END_V2] COUNT=%0d",event_seq);
$display("[SVUT_OBLIGATION_V1] CH=quick BEAT=0 FIELD=result REQUIRED=4 CHECKED=%0d MISSED=%0d UNKNOWN=%0d DIFF=%0d UNREACHED=0 WAIVED=0 MASK=0fff REASON=-",checked_count,4-checked_count,unknown_result,diff_result);
$display("[SVUT_OBLIGATIONS_END_V1] COUNT=1");
if(checked_count!=4) errors=errors+1;
end
$display("[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
if(errors==0)begin $display("[TB_TOP] SIMULATION PASS"); $finish; end else begin $display("[TB_TOP] SIMULATION FAIL"); $fatal(1,"E04 quick check failed"); end
end
endmodule
