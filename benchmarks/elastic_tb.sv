// Portable harness for the generated predicates. Icarus does not run the OOP UT.
module tb;
    bit clk, rst_n, in_valid, ready;
    logic [15:0] din, expected, dout;
    wire in_ready, in_stall, out_valid;
    wire SINK = DRIVE;
    elastic dut(.*);
    wire take = ACCEPT;
    wire give = RETIRE;
    integer n, cycles, sent, received, blocked, held;
    bit pending, was_blocked;
    logic [15:0] saved;
    always #5 clk = !clk;
    initial begin
        if (!$value$plusargs("N=%d",n)) n=100;
        cycles=0; sent=0; received=0; blocked=0; held=0;
        repeat (2) @(negedge clk);
        rst_n=1; in_valid=1; din=0;
        while (received<n) begin
            @(posedge clk);
            cycles++;
            if (cycles>n*10+500) $fatal(1,"timeout");
            if (was_blocked && (!out_valid || dout !== saved)) $fatal(1,"unstable output");
            was_blocked = out_valid && !give;
            saved = dout;
            if (give) begin
                if (!pending) $fatal(1,"extra");
                if (dout !== expected) $fatal(1,"mismatch");
                received++; pending=0;
            end
            if (take) begin
                if (pending) $fatal(1,"missing");
                pending=1; sent++; expected=din + 1'b1;
            end else if (in_valid) blocked++;
            held = take;
            @(negedge clk);
            if (held) begin
                din=din+1; in_valid=sent<n;
            end
            // Long stall, then reset while a word is blocked, then periodic bursts.
            ready = cycles>32 && (cycles%11)<7;
            if (cycles==15) begin
                #1 rst_n=0; #2;
                if (out_valid !== 0) $fatal(1,"reset");
                pending=0; was_blocked=0; sent=0; received=0;
                din=0; in_valid=1; rst_n=1;
            end
        end
        if (sent!=n || pending || !blocked) $fatal(1,"accounting");
        $display("PASS accepted=%0d retired=%0d cycles=%0d blocked=%0d",sent,received,cycles,blocked);
        $finish;
    end
endmodule
