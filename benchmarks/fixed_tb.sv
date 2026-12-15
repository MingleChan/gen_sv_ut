module tb #(parameter integer LAT=2);
    bit clk, rst_n;
    logic [15:0] din, dout;
    integer n, i;
    pipe dut(.*);
    always #5 clk = !clk;
    initial begin
        if (!$value$plusargs("N=%d",n)) n=1000;
        repeat (2) @(negedge clk);
        rst_n = 1;
        for (i=0; i<n+LAT; i++) begin
            din = i+1;
            @(posedge clk);
            // Observe the value before nonblocking updates, as with mon_cb.
            if (i>=LAT && dout !== 16'(i-LAT+1)) $fatal(1,"mismatch at %0d",i);
            @(negedge clk);
        end
        #1 rst_n=0;
        #1 if (dout !== 0) $fatal(1,"reset failed");
        $display("PASS latency=%0d compared=%0d", LAT, n);
        $finish;
    end
endmodule
