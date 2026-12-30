// Independent 50-transfer reference. No expected value is read from the DUT.
// Tick 38 contains the failing transfer. Idle samples continue through tick
// 75 so a complete +/-32 tick window can be examined in the same timebase.
`timescale 1ns/1ps
module check #(parameter STEP=1);
    logic clk=0, rst_n=0, in_valid=0;
    logic [15:0] din=0, dout;
    integer delta, seq=0, errors=0, count=0, tick;
    logic [15:0] expected;
    string run_id, task_id, wave;
    logic [16383:0] switching={16384{1'b1}};
    increment #(.STEP(STEP)) dut(.*);
    always #5 clk=~clk;

    initial if ($test$plusargs("LARGE")) begin
        // Real VCD transitions instead of padding or post-run file edits.
        repeat (1400) begin
            #0.1 switching[16382:0] = ~switching[16382:0];
        end
    end

    task automatic record(input string event_name, input string result_name,
                          input string field_name, input logic [15:0] observed);
        seq=seq+1;
        $write("[SVUT_EVENT_V2] {\"schema\":\"svut.event.v2\",\"run_id\":\"%0s\",\"task_id\":\"%0s\",\"event_seq\":%0d,",run_id,task_id,seq);
        $write("\"domain\":\"clk\",\"epoch\":1,\"tick\":%0d,\"sim_time_fs\":\"%0d\",\"sample_region\":\"posedge\",\"channel\":\"ADD\",",tick,$time*1000000);
        // Keep the raw output pin samples as one physical signal across
        // cycles. The separate COMPARE and din events link each transfer.
        if (in_valid && (field_name=="din" || event_name=="COMPARE"))
            $write("\"input_seq\":%0d,\"beat\":0,",tick-1);
        else $write("\"input_seq\":null,\"beat\":null,");
        $write("\"event\":\"%0s\",\"field\":\"%0s\",\"width\":16,",event_name,field_name);
        if (event_name=="COMPARE") $write("\"expected\":\"%016b\",\"compare_mask\":\"1111111111111111\",",expected);
        else $write("\"expected\":null,\"compare_mask\":null,");
        $display("\"actual\":\"%016b\",\"result\":\"%0s\"}",observed,result_name);
    endtask

    initial begin
        if (!$value$plusargs("EVENT_RUN=%s",run_id) || !$value$plusargs("EVENT_TASK=%s",task_id)
            || !$value$plusargs("GOLDEN_STEP=%d",delta)) $fatal(1,"missing task identity or reference");
        if ($value$plusargs("VCD_PATH=%s",wave)) begin
            $dumpfile(wave);
            $dumpvars(0,check);
        end
        if ($test$plusargs("WATCHDOG")) begin
            repeat(100) @(negedge clk);
            $display("[TB_TOP] SIMULATION FAIL (WATCHDOG TIMEOUT)");
            $finish;
        end
        @(negedge clk);
        rst_n=1;
        $display("[SVUT_EVENTS_BEGIN_V2]");
        for(tick=1; tick<=75; tick=tick+1) begin
            in_valid=(tick<=50);
            din=in_valid ? tick-1 : 0;
            expected=din+delta;
            @(posedge clk);
            record("SAMPLE","OK","din",din);
            record("SAMPLE","OK","dout",dout);
            if(in_valid) begin
                count=count+1;
                if (dout!==expected) begin
                    errors=errors+1;
                    record("COMPARE","DIFF","dout",dout);
                    $display("[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=%0d CYCLE=%0d FIELD=dout EXP=0x%04h ACT=0x%04h",tick,tick,expected,dout);
                end else record("COMPARE","MATCH","dout",dout);
                if (tick==1 && $test$plusargs("CANCEL_AFTER_FIRST")) begin
                    $display("[TB_TOP] Runtime override +CANCEL_AFTER_FIRST");
                    $fflush();
                    repeat(120000000) @(negedge clk);
                    $fatal(1,"expected a user stop");
                end
            end
            @(negedge clk);
        end
        $display("[SVUT_EVENTS_END_V2] COUNT=%0d",seq);
        if(count!=50) $fatal(1,"incomplete checks");
        $display("[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=50 CHECKED=%0d MISSED=0 UNKNOWN=0 DIFF=%0d",count,errors);
        $display("[SVUT_FIELDS_END_V1] COUNT=1");
        if(errors) $display("[TB_TOP] SIMULATION FAIL");
        else $display("[TB_TOP] SIMULATION PASS");
        $finish;
    end
endmodule
