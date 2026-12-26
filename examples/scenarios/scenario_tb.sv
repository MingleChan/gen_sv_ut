// Standalone replay for examples/demo_alu.sv. Specify +MEM=file and optionally +N=cycles.
module scenario_tb #(parameter integer W = 16);
    localparam integer BITS = 2*W + 3;
    localparam integer DIGITS = (BITS+3)/4;
    localparam integer LIMIT = 65536;
    logic [BITS-1:0] vectors [0:LIMIT-1];
    string path;
    integer cycles = 0, expected_count;

    logic clk = 0, rst_n = 0, valid_i = 0, opcode_i = 0;
    logic [W-1:0] data_a_i = 0, data_b_i = 0;
    wire valid_o, carry_o;
    wire [W-1:0] result_o;
    demo_alu #(.W(W)) dut (.*);
    always #5 clk = ~clk;

    // Reject short, wide and unknown words before $readmemh can pad/truncate.
    task automatic load_vectors;
        integer fd, c, digit, col;
        begin
            if (!$value$plusargs("MEM=%s", path)) $fatal(1, "missing +MEM");
            fd = $fopen(path, "rb");
            if (!fd) $fatal(1, "cannot open %s", path);
            c = $fgetc(fd);
            while (c != -1) begin
                if (cycles == LIMIT) $fatal(1, "too many vectors");
                for (col = 0; col < DIGITS; col = col+1) begin
                    if (c >= 48 && c <= 57) digit = c - 48; // 0..9
                    else if (c >= 97 && c <= 102) digit = c - 97 + 10; // a..f
                    else $fatal(1, "invalid hex line=%0d", cycles+1);
                    if (col == 0 && digit >= (1 << (BITS%4)))
                        $fatal(1, "nonzero padding line=%0d", cycles+1);
                    c = $fgetc(fd);
                end
                if (c == 13) c = $fgetc(fd);
                if (c != 10) $fatal(1, "expected newline line=%0d", cycles+1);
                cycles = cycles+1;
                c = $fgetc(fd);
            end
            $fclose(fd);
            if (!cycles) $fatal(1, "empty vector file");
            if ($value$plusargs("N=%d", expected_count) && expected_count !== cycles)
                $fatal(1, "cycle count mismatch");
            $readmemh(path, vectors, 0, cycles-1);
        end
    endtask

    integer resets = 0, accepted = 0, bubbles = 0, flushed = 0, checked = 0;
    logic pending = 0;
    logic [W-1:0] expected_result;
    logic expected_carry;

    task automatic tick(input logic [BITS-1:0] word, input integer beat);
        logic reset;
        begin
            @(negedge clk);
            {reset, valid_i, opcode_i, data_a_i, data_b_i} = word;
            rst_n = !reset;
            @(posedge clk);
            #1; // Sample after the DUT's nonblocking assignments.
            if (reset) begin
                resets = resets+1;
                if (pending) flushed = flushed+1;
                pending = 0;
                if ({valid_o,carry_o,result_o} !== '0)
                    $fatal(1, "reset mismatch beat=%0d", beat);
            end else begin
                if (valid_o !== pending)
                    $fatal(1, "valid mismatch beat=%0d got=%b expected=%b", beat, valid_o, pending);
                if (pending) begin
                    if ({carry_o,result_o} !== {expected_carry,expected_result})
                        $fatal(1, "data mismatch beat=%0d got=%h expected=%h", beat,
                               {carry_o,result_o}, {expected_carry,expected_result});
                    checked = checked+1;
                end
                pending = valid_i;
                if (valid_i) begin
                    accepted = accepted+1;
                    expected_result = opcode_i ? data_a_i ^ data_b_i : data_a_i + data_b_i;
                    expected_carry = !opcode_i && (expected_result < data_a_i);
                end else if (beat <= cycles) bubbles = bubbles+1;
            end
        end
    endtask

    initial begin
        if (W < 1 || W > 256) $fatal(1, "W outside 1..256");
        load_vectors();
        // One initial reset edge, including for scenarios starting with traffic.
        @(posedge clk);
        for (integer i = 0; i < cycles; i = i+1) begin
            if (^vectors[i] === 1'bx) $fatal(1, "unloaded vector line=%0d", i+1);
            tick(vectors[i], i+1);
        end
        tick('0, cycles+1);
        tick('0, cycles+2);
        if (checked + flushed != accepted) $fatal(1, "transaction count mismatch");
        $display("PASS W=%0d cycles=%0d reset=%0d valid=%0d bubble=%0d flushed=%0d checked=%0d",
                 W, cycles, resets, accepted, bubbles, flushed, checked);
        $finish;
    end
endmodule
