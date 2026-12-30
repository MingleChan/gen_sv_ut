`timescale 1ns/1ps
module svut_quick_top;
logic q_clk='0;
logic q_rst_n=1'b1;
logic q_valid_i='0;
logic q_opcode_i='0;
logic [12:0] q_data_a_i='0;
logic [12:0] q_data_b_i='0;
wire q_valid_o;
wire q_carry_o;
wire [12:0] q_result_o;
always #5 q_clk=~q_clk;
blueprint_pipeline_alu #(.W(13)) dut(.clk(q_clk),.rst_n(q_rst_n),.valid_i(q_valid_i),.opcode_i(q_opcode_i),.data_a_i(q_data_a_i),.data_b_i(q_data_b_i),.valid_o(q_valid_o),.carry_o(q_carry_o),.result_o(q_result_o));
localparam integer N=12; integer cycle=0, errors=0;
logic [3:0] four_state_probe=4'b10xz;
task automatic issue(input string kind); begin errors=errors+1; $display("[FLOW_ISSUE] KIND=%s CYCLE=%0d",kind,cycle); end endtask
localparam integer W=13;
integer sent=0, ck_data=0, ck_carry=0, diff_data=0, diff_carry=0, unknown_data=0, unknown_carry=0;
logic prev_valid=0; logic [W:0] prev_expected='0;
initial begin
$display("[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
if($bits(dut.clk)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=clk"); $fatal(1); end
if($bits(dut.rst_n)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=rst_n"); $fatal(1); end
if($bits(dut.valid_i)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=valid_i"); $fatal(1); end
if($bits(dut.opcode_i)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=opcode_i"); $fatal(1); end
if($bits(dut.data_a_i)!=13) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=data_a_i"); $fatal(1); end
if($bits(dut.data_b_i)!=13) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=data_b_i"); $fatal(1); end
if($bits(dut.valid_o)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=valid_o"); $fatal(1); end
if($bits(dut.carry_o)!=1) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=carry_o"); $fatal(1); end
if($bits(dut.result_o)!=13) begin $display("[FLOW_ISSUE] KIND=PORT_WIDTH FIELD=result_o"); $fatal(1); end
if(four_state_probe !== 4'b10xz || four_state_probe === 4'b1000 || ^four_state_probe !== 1'bx) begin $display("[FLOW_ISSUE] KIND=FOUR_STATE_UNAVAILABLE"); $fatal(1); end
$dumpfile("quick.vcd"); $dumpvars(0,svut_quick_top);
#1 q_rst_n=1'b0; repeat(2) @(negedge q_clk); #1; q_rst_n=1'b1;
for(cycle=0;cycle<27;cycle=cycle+1) begin
case(cycle)
0: begin q_data_a_i=13'd8191; q_data_b_i=13'd1; q_opcode_i=1'd0; q_valid_i=1'd1; end
1: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
2: begin q_data_a_i=13'd8191; q_data_b_i=13'd0; q_opcode_i=1'd1; q_valid_i=1'd1; end
3: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
4: begin q_data_a_i=13'd5; q_data_b_i=13'd9; q_opcode_i=1'd0; q_valid_i=1'd1; end
5: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
6: begin q_data_a_i=13'd4; q_data_b_i=13'd12; q_opcode_i=1'd1; q_valid_i=1'd1; end
7: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
8: begin q_data_a_i=13'd8191; q_data_b_i=13'd1; q_opcode_i=1'd0; q_valid_i=1'd1; end
9: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
10: begin q_data_a_i=13'd8191; q_data_b_i=13'd0; q_opcode_i=1'd1; q_valid_i=1'd1; end
11: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
12: begin q_data_a_i=13'd9; q_data_b_i=13'd13; q_opcode_i=1'd0; q_valid_i=1'd1; end
13: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
14: begin q_data_a_i=13'd8; q_data_b_i=13'd16; q_opcode_i=1'd1; q_valid_i=1'd1; end
15: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
16: begin q_data_a_i=13'd8191; q_data_b_i=13'd1; q_opcode_i=1'd0; q_valid_i=1'd1; end
17: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
18: begin q_data_a_i=13'd8191; q_data_b_i=13'd0; q_opcode_i=1'd1; q_valid_i=1'd1; end
19: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
20: begin q_data_a_i=13'd13; q_data_b_i=13'd17; q_opcode_i=1'd0; q_valid_i=1'd1; end
21: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
22: begin q_data_a_i=13'd12; q_data_b_i=13'd20; q_opcode_i=1'd1; q_valid_i=1'd1; end
23: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
24: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
25: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
26: begin q_data_a_i=13'd0; q_data_b_i=13'd0; q_opcode_i=1'd0; q_valid_i=1'd0; end
default: $fatal(1,"invalid scene cycle"); endcase

@(posedge q_clk); #1;
if(q_valid_o !== prev_valid) issue("ALU_VALID_SEQUENCE");
if(prev_valid && q_valid_o===1'b1) begin

ck_data=ck_data+1; if(^q_result_o===1'bx) unknown_data=unknown_data+1;
if(q_result_o!==prev_expected[W-1:0]) diff_data=diff_data+1;

ck_carry=ck_carry+1; if(q_carry_o!==1'b0 && q_carry_o!==1'b1) unknown_carry=unknown_carry+1;
if(q_carry_o!==prev_expected[W]) diff_carry=diff_carry+1;
end
prev_valid=q_valid_i; if(q_valid_i) begin sent=sent+1;
prev_expected=q_opcode_i?{1'b0,q_data_a_i^q_data_b_i}:{1'b0,q_data_a_i}+{1'b0,q_data_b_i};end
@(negedge q_clk); #1;
end
if(sent!=N)issue("ALU_STIMULUS_COUNT");
$display("[ALU_BLUEPRINT_TRACE] accepted=%0d rows=%0d",sent,cycle);
$display("[SVUT_OBLIGATION_V1] CH=quick BEAT=0 FIELD=result_o REQUIRED=%0d CHECKED=%0d MISSED=%0d UNKNOWN=%0d DIFF=%0d UNREACHED=0 WAIVED=0 MASK=1fff REASON=-", N,ck_data,N-ck_data,unknown_data,diff_data);
$display("[SVUT_OBLIGATION_V1] CH=quick BEAT=0 FIELD=carry_o REQUIRED=%0d CHECKED=%0d MISSED=%0d UNKNOWN=%0d DIFF=%0d UNREACHED=0 WAIVED=0 MASK=1 REASON=-", N,ck_carry,N-ck_carry,unknown_carry,diff_carry);
$display("[SVUT_OBLIGATIONS_END_V1] COUNT=2");
$display("[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
if(errors==0&&ck_data==N&&ck_carry==N&&unknown_data==0&&unknown_carry==0&&diff_data==0)begin $display("[TB_TOP] SIMULATION PASS"); $finish; end else begin $display("[TB_TOP] SIMULATION FAIL"); $fatal(1,"E04 quick check failed"); end
end
endmodule
