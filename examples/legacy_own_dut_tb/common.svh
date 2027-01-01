// One free-running verification clock. Drive between edges, sample after NBA.
`define FIXTURE \
    logic clk = 0, rst_n = 0; \
    integer checks = 0; \
    always #5 clk = ~clk; \
    initial begin #10000000; $fatal(1, "watchdog"); end \
    task automatic step; @(posedge clk); #1; endtask \
    task automatic reset; rst_n = 0; repeat (2) step(); rst_n = 1; endtask

`define CHECK(actual, reference_value) \
    begin \
        if ((actual) !== (reference_value)) \
            $fatal(1, "%m t=%0t %s expected=%h got=%h", $time, `"actual`", reference_value, actual); \
        checks = checks + 1; \
    end

`define DONE \
    if (checks == 0) $fatal(1, "no checks"); \
    $display("RM_PASS checks=%0d", checks); \
    $finish;

// One activation cover per assertion, separate from functional bins.
`define SAME(id, trigger, requirement) \
    ap_``id: assert property (@(posedge clk) disable iff (!rst_n) (trigger) |-> (requirement)); \
    active_``id: cover property (@(posedge clk) disable iff (!rst_n) (trigger));
`define NEXT(id, trigger, requirement) \
    ap_``id: assert property (@(posedge clk) disable iff (!rst_n) (trigger) |=> (requirement)); \
    active_``id: cover property (@(posedge clk) disable iff (!rst_n) (trigger) ##1 1'b1);
`define BIN(id, condition) \
    bin_``id: cover property (@(posedge clk) disable iff (!rst_n) (condition));
