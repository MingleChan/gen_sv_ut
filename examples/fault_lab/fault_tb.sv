`timescale 1ns/1ps
// Standalone port-level oracle for examples/demo_alu.sv. No generated TB or RM.
module fault_tb #(parameter integer W = 16);
    logic clk = 0, rst_n = 1, valid_i = 0, opcode_i = 0;
    logic [W-1:0] data_a_i = 0, data_b_i = 0;
    wire valid_o, carry_o;
    wire [W-1:0] result_o;
    demo_alu #(.W(W)) dut (.*);

    localparam logic [W-1:0] MAXIMUM = '1;
    localparam logic [W-1:0] HIGH_BIT = 1'b1 << (W-1);
    // Icarus 12 vvp crashes on a dynamic string case selector.
    reg [8*32-1:0] scenario;
    bit check_result, check_carry;
    logic pending = 0;
    logic [W:0] expected = 0;
    integer cycle = 0, sent = 0, flushed = 0, due = 0, seen = 0;
    integer paired = 0, fields = 0, errors = 0;

    task automatic report(input string reason);
        errors = errors + 1;
        $display("FAULT_EVENT %0d %s %b %b", cycle, reason,
                 {pending, expected}, {valid_o, carry_o, result_o});
    endtask

    task automatic sample;
        if (pending) due = due + 1;
        if (valid_o === 1'b1) seen = seen + 1;
        if ((valid_o !== 1'b0) && (valid_o !== 1'b1))
            report("UNKNOWN_VALID");
        else if (valid_o !== pending) begin
            if (pending) report("MISSING_VALID");
            else report("EXTRA_VALID");
        end else if (pending) begin
            paired = paired + 1;
            if (check_carry) begin
                fields = fields + 1;
                if (^carry_o === 1'bx) report("UNKNOWN_CARRY");
                else if (carry_o !== expected[W]) report("CARRY");
            end
            if (check_result) begin
                fields = fields + 1;
                if (^result_o === 1'bx) report("UNKNOWN_RESULT");
                else if (result_o !== expected[W-1:0]) report("RESULT");
            end
        end
    endtask

    // Drive while low. After the NBA updates at edge n, check the request
    // sampled at n-1, then compute the next expectation solely from inputs.
    task automatic tick(input bit issue, op, input logic [W-1:0] a, b);
        logic [W-1:0] low_sum;
        valid_i = issue;
        opcode_i = op;
        data_a_i = a;
        data_b_i = b;
        cycle = cycle + 1;
        #5 clk = 1;
        #1 sample();
        pending = issue;
        expected = '0;
        if (issue) begin
            sent = sent + 1;
            low_sum = a + b;
            if (op) expected = {1'b0, a ^ b};
            else expected = {low_sum < a, low_sum};
        end
        #4 clk = 0;
    endtask

    task automatic idle;
        tick(0, 0, '0, '0);
    endtask

    task automatic reset_dut(input bit midstream);
        if (pending) flushed = flushed + 1;
        pending = 0;
        expected = '0;
        rst_n = 0;
        // Check asynchronous assertion before the next clock while an
        // earlier nonzero response is live. Also hold through a rising edge.
        #1;
        if (midstream && {valid_o, carry_o, result_o} !== '0)
            report("ASYNC_RESET");
        #4 clk = 1;
        #1;
        if ({valid_o, carry_o, result_o} !== '0) report("RESET");
        #4 clk = 0;
        rst_n = 1;
    endtask

    initial begin
        if (!$value$plusargs("CASE=%s", scenario)) scenario = "burst";
        check_result = !$test$plusargs("NO_CHECKS");
        check_carry = check_result && !$test$plusargs("NO_CARRY");
        reset_dut(0);
        case (scenario)
            "carry": tick(1, 0, MAXIMUM, 1);
            "zero":  tick(1, 0, '0, '0);
            "xor":   tick(1, 1, MAXIMUM, HIGH_BIT);
            "empty": idle();
            "burst": begin
                tick(1, 0, MAXIMUM, 1);
                tick(1, 1, HIGH_BIT, '0);
                tick(1, 0, '0, '0);
                tick(1, 0, HIGH_BIT, HIGH_BIT);
                idle();
                tick(1, 1, MAXIMUM, HIGH_BIT);
            end
            "reset": begin
                tick(1, 0, MAXIMUM, 1);
                tick(1, 1, MAXIMUM, '0);
                reset_dut(1);
                idle();
                tick(1, 0, '0, HIGH_BIT);
            end
            default: $fatal(1, "Unsupported CASE=%0s", scenario);
        endcase
        // Drain the pipeline and keep checking for unsolicited responses.
        repeat (3) idle();
        if (sent == 0) report("NO_INPUT");
        else if (due == 0) report("NO_EXPECTATION");
        if (fields != 2 * paired) report("UNCHECKED");
        if (pending || sent != flushed + due) report("UNDRAINED");
        $display("FAULT_SUMMARY %0s %0d %0d %0d %0d %0d %0d %0d %0d",
                 scenario, W, cycle, sent, flushed, due, seen, fields, errors);
        if (errors != 0) $fatal(1, "FAULT_ORACLE_REJECT");
        $finish;
    end
endmodule
