// Real four-state procedural sampler capability probe. The generated
// production clocking #1step path is elaborated and executed separately.
module p07_fourstate_dut;
    timeunit 1ns; timeprecision 1ps;
    logic clk=0,rst=0,armed=0;
    logic [1:0] gates=0;
    logic [7:0] token=0;
    svut_p07_observer #(.NEG_EDGE(0),.RESET_ACTIVE(0),.GATE_WIDTH(2),.TOKEN_WIDTH(8)) u(
        .clk(clk),.reset_pin(rst),.armed(armed),.gates(gates),.token(token));
    always #5ns clk=~clk;
    always @(u.reset_revision) if(u.reset_revision!=0)
        $display("R %0d %0d %0d %b",u.reset_time_fs,u.reset_epoch,u.reset_tick,u.reset_value);
    always @(u.sample_revision) if(u.sample_revision!=0)
        $display("S %0d %0d %0d %0d %b %b",u.sample_time_fs,u.sample_epoch,u.sample_tick,u.sample_kind,u.sample_gates,u.sample_token);
    initial begin
        armed<=1;#2ns;rst=1;gates=2'b11;token=8'b10100101;  // t5 known
        #8ns;gates=2'b11;token=8'bxz000101;                 // t15 X/Z token
        #10ns;gates=2'b1x;token=8'b01010101;                // t25 X gate
        #10ns;gates=2'bz0;token=8'b00000000;                // t35 Z gate
        #10ns;gates=2'b00;                                 // t45 inactive
        #2ns;rst=0; #8ns;rst=1;gates=2'b11;token=8'b00111100; // t55 epoch2
        #10ns;gates=0;
        #1ns;armed=0;
        $display("END %0d %0d %0d %0d %0d",u.samples,u.resets,u.ticks_total,u.unknown_rows,u.overflow);
        $finish;
    end
endmodule
