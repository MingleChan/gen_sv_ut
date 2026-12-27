`timescale 1ns/1ps
// Scripted peer for deterministic protocol violations. All calls start and
// finish at falling edges. The checker and driver act at rising edges.
module flow_protocol_tb;
    logic clk = 0, rst_n = 1;
    always #5 clk = !clk;
    logic req_ready = 1, change = 0, withdraw = 0;
    wire drive_valid, failed;
    wire [7:0] drive_word;
    wire req_valid = drive_valid && !withdraw;
    wire [7:0] req_payload = drive_word ^ {7'd0, change};
    logic rsp_valid = 0, rsp_ready = 1;
    logic [7:0] rsp_payload;
    logic [63:0] rsp_epoch, rsp_seq;
    logic flush = 0, kill = 0;
    logic [63:0] kill_epoch, kill_seq;
    wire [63:0] epoch, next_seq;
    reg [255:0] scenario;
    bit sent;

    rv_driver source(.clk, .rst_n, .ready(req_ready), .valid(drive_valid), .payload(drive_word));
    rv_checker #(.MAX_LATENCY(4), .CAPACITY(4)) check_i (
        .clk, .rst_n, .req_valid, .req_ready, .req_payload, .expected_rsp(req_payload),
        .rsp_valid, .rsp_ready, .rsp_payload, .rsp_epoch, .rsp_seq,
        .flush, .kill, .kill_epoch, .kill_seq, .epoch, .next_seq, .failed);

    task automatic reset_bus;
        #1 rst_n = 0;
        repeat (2) @(negedge clk);
        rst_n = 1;
    endtask

    task automatic submit(input logic [7:0] word);
        req_ready = 1;
        source.send(word, sent);
        if (!sent) $fatal(1, "unexpected abort");
        @(negedge clk);
    endtask

    task automatic answer(input logic [63:0] number, input logic [7:0] word,
                          input bit ready = 1, input bit stale = 0);
        rsp_valid = 1;
        rsp_ready = ready;
        rsp_epoch = stale ? epoch - 1 : epoch;
        rsp_seq = number;
        rsp_payload = word;
        @(negedge clk);
        rsp_valid = 0;
        rsp_ready = 1;
    endtask

    task automatic stalled(input integer cycles, input logic blocked = 0);
        req_ready = blocked;
        fork
            source.send(8'ha4, sent);
            begin
                repeat (cycles) begin
                    @(posedge clk);
                    if (drive_valid !== 1 || drive_word !== 8'ha4)
                        $fatal(1, "driver changed an outstanding offer");
                    @(negedge clk);
                    if (check_i.accepted != 0) $fatal(1, "premature acceptance");
                end
                change = scenario == "change";
                req_ready = 1;
                @(negedge clk);
                change = 0;
            end
        join
        if (!sent || drive_valid || check_i.accepted != 1) $fatal(1, "bad transfer count");
        answer(0, scenario == "change" ? 8'ha5 : 8'ha4);
    endtask

    task automatic cancel_id(input logic [63:0] number, input bit old_epoch = 0);
        kill = 1;
        kill_seq = number;
        kill_epoch = old_epoch ? epoch - 1 : epoch;
        @(negedge clk);
        kill = 0;
    endtask

    initial begin
        if (!$value$plusargs("CASE=%s", scenario)) $fatal(1, "missing case");
        reset_bus();
        case (scenario)
            "stall0": stalled(0);
            "stall1": stalled(1);
            "stall8": stalled(8);
            "ready_x": stalled(2, 1'bx);
            "ready_z": stalled(2, 1'bz);
            "change": stalled(1);
            "mid_change": begin
                req_ready = 0;
                fork
                    source.send(8'h13, sent);
                    begin
                        @(negedge clk);
                        change = 1;
                        @(negedge clk);
                        change = 0;
                        @(negedge clk);
                        req_ready = 1;
                        @(negedge clk);
                    end
                join
                answer(0, 8'h13);
            end
            "withdraw": begin
                req_ready = 0;
                fork
                    source.send(8'h13, sent);
                    begin
                        @(negedge clk);
                        withdraw = 1;
                        @(negedge clk);
                        withdraw = 0;
                        req_ready = 1;
                        @(negedge clk);
                    end
                join
                answer(0, 8'h13);
            end
            "abort": begin
                req_ready = 0;
                fork
                    source.send(8'h13, sent);
                    begin
                        @(negedge clk);
                        #1 rst_n = 0;
                        #1;
                        if (drive_valid || drive_word !== 0) $fatal(1, "asynchronous abort failed");
                        @(negedge clk);
                        rst_n = 1;
                    end
                join
                if (sent || check_i.accepted) $fatal(1, "aborted request consumed");
                submit(9); answer(0, 9);
            end
            "comb": fork submit(6); answer(0, 6); join
            "bounded": begin submit(5); repeat (3) @(negedge clk); answer(0, 5); end
            "held": begin submit(5); repeat (8) answer(0, 5, 0); answer(0, 5); end
            "rsp_change": begin submit(5); answer(0, 5, 0); answer(0, 4); end
            "drop": begin submit(5); submit(6); answer(1, 6); end
            "replay": begin submit(5); answer(0, 5); answer(0, 5); end
            "late": begin submit(5); repeat (4) @(negedge clk); answer(0, 5); end
            "timeout": begin submit(5); repeat (5) @(negedge clk); end
            "missing": submit(5);
            "extra": answer(0, 5);
            "data": begin submit(5); answer(0, 6); end
            "unknown": begin submit(8'hxx); answer(0, 8'hxx); end
            "tag_x": begin submit(5); answer('x, 5); end
            "reset", "stale": begin
                submit(5); submit(6);
                reset_bus();
                if (epoch != 2 || next_seq || check_i.pending || check_i.cancelled != 2)
                    $fatal(1, "incorrect reset generation");
                submit(5);
                if (scenario == "stale") begin
                    answer(0, 5, 1, 1);
                    if (check_i.pending != 1 || check_i.checked != 0) $fatal(1, "stale match");
                end
                answer(0, 5);
            end
            "flush": begin
                submit(5); submit(6);
                flush = 1;
                submit(7);
                flush = 0;
                answer(2, 7);
            end
            "kill": begin
                submit(5); submit(6); submit(7);
                cancel_id(1);
                answer(0, 5); answer(2, 7);
            end
            "kill_miss": begin submit(5); cancel_id(0, 1); cancel_id(77); answer(0, 5); end
            "kill_held": begin
                submit(5); answer(0, 5, 0); cancel_id(0);
                submit(6); answer(1, 6);
            end
            "kill_x": begin submit(5); cancel_id('x); answer(0, 5); end
            "reset_only": begin submit(5); submit(6); reset_bus(); end
            "sticky": begin
                submit(5); answer(0, 6);
                reset_bus();
                submit(7); answer(0, 7);
            end
            "only_cancel": begin
                submit(5); submit(6);
                flush = 1;
                @(negedge clk);
                flush = 0;
            end
            "cancel_replay": begin
                submit(5); cancel_id(0); submit(6); answer(0, 5); answer(1, 6);
            end
            default: $fatal(1, "unknown case");
        endcase
        check_i.finish_check();
        $finish;
    end

    initial begin
        repeat (100) @(posedge clk);
        $fatal(1, "Protocol watchdog");
    end
endmodule
