module c05_bench;
    timeunit 1ns; timeprecision 1ps;
    logic clk=0,rst_n=0,sel0=1,sel1=0,step0=0,step1=0;
    logic y0,y1;
    logic [1:0] state0,state1;
    c05_unit u0(clk,rst_n,sel0,step0,y0,state0);
    c05_unit u1(clk,rst_n,sel1,step1,y1,state1);
    always #5ns clk=~clk;
    initial begin
        repeat(2) @(negedge clk);
        rst_n=1;
        step0=1;
        repeat(2) @(negedge clk);
        if(y0!==1'b1 || y1!==1'b0 || state0!==2'd2 || state1!==2'd0)
            $fatal(1,"C05 actual physical branch/FSM evidence wrong");
        step0=0;
        repeat(2) @(negedge clk);
        if(state0!==2'd0 || state1!==2'd0)
            $fatal(1,"C05 actual physical FSM return wrong");
        $display("[C05_REAL_DUT] u0_y=%0d u1_y=%0d u0_state=%0d u1_state=%0d",y0,y1,state0,state1);
        $finish;
    end
endmodule
