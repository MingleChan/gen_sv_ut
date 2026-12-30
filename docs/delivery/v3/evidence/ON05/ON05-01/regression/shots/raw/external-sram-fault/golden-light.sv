`timescale 1ns/1ps
module svut_quick_top;
    logic clk=0,rst_n=1;
    always #5 clk=~clk;
    longint unsigned tick=0,epoch=1;
    always @(posedge clk)tick<=tick+1;
    logic[3:0] four_state_probe=4'b10xz;
    integer errors=0;
    task automatic issue(input string kind);
        errors=errors+1;
        $display("[FLOW_ISSUE] KIND=%s CYCLE=%0d",kind,tick);
    endtask
    task automatic start_test();
        $display("[SVUT_BACKEND_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
        if(four_state_probe!==4'b10xz||^four_state_probe!==1'bx)$fatal(1,"four state unavailable");
        $dumpfile("quick.vcd");$dumpvars(0,svut_quick_top);
        #1 rst_n=0;repeat(3)@(negedge clk);#1 rst_n=1;
        @(negedge clk);
    endtask
    task automatic stop_test(input bit ok);
        $display("[SVUT_BACKEND_END_V1] LEVEL=L1 QUALIFICATION=LIMITED SMOKE=1");
        if(ok)$display("[TB_TOP] SIMULATION PASS");
        else $display("[TB_TOP] SIMULATION FAIL");
        $finish;
    endtask
    initial begin #100000ns;$fatal(1,"Blueprint watchdog");end
localparam integer W=16;

    logic req_valid=0,rsp_ready=0;
    wire req_ready,rsp_valid;
    wire[W-1:0] rsp_data;
    longint unsigned sequence_count=0,offered=0,accepted=0,available=0,completed=0;
    integer checked=0,unknown_data=0,diffs=0,wait_ready=0,wait_available=0;
    bit transfer_active=0;
    string event_run,event_task;
    // No response may appear outside an actual physical pending request.
    always @(posedge clk) if(rst_n===1'b1) begin
        if(!transfer_active&&rsp_valid!==1'b0)issue("EXTRA");
        if((req_ready!==1'b0&&req_ready!==1'b1)||(rsp_valid!==1'b0&&rsp_valid!==1'b1))
            issue("CONTROL_X");
    end
    function automatic string maybe_number(input longint signed n);
        if(n<0)return "null";
        return $sformatf("%0d",n);
    endfunction
    task automatic evt(input string kind,input longint signed origin,input bit beat_known);
        string beat_text;
        if(beat_known)beat_text="0";else beat_text="null";
        sequence_count=sequence_count+1;
        $display("[SVUT_EVENT_V2] {\"schema\":\"svut.event.v2\",\"run_id\":\"%s\",\"task_id\":\"%s\",\"event_seq\":%0d,\"domain\":\"clk\",\"epoch\":%0d,\"tick\":%0d,\"sim_time_fs\":\"%0d\",\"sample_region\":\"pre_nba_edge\",\"channel\":\"default\",\"input_seq\":%s,\"beat\":%s,\"event\":\"%s\",\"field\":null,\"width\":null,\"expected\":null,\"actual\":null,\"compare_mask\":null,\"result\":\"OK\"}",
            event_run,event_task,sequence_count,epoch,tick,longint'($time)*1000000,maybe_number(origin),beat_text,kind);
    endtask
    task automatic compare_data(input longint unsigned origin,input logic[W-1:0] expected,input logic[W-1:0] actual);
        string result;
        checked=checked+1;
        if(^actual===1'bx)begin unknown_data=unknown_data+1;result="UNKNOWN";end
        else if(actual!==expected)begin diffs=diffs+1;result="DIFF";end
        else result="MATCH";
        sequence_count=sequence_count+1;
        $display("[SVUT_EVENT_V2] {\"schema\":\"svut.event.v2\",\"run_id\":\"%s\",\"task_id\":\"%s\",\"event_seq\":%0d,\"domain\":\"clk\",\"epoch\":%0d,\"tick\":%0d,\"sim_time_fs\":\"%0d\",\"sample_region\":\"pre_nba_edge\",\"channel\":\"default\",\"input_seq\":%0d,\"beat\":0,\"event\":\"COMPARE\",\"field\":\"rsp_data\",\"width\":%0d,\"expected\":\"%b\",\"actual\":\"%b\",\"compare_mask\":\"%b\",\"result\":\"%s\"}",
            event_run,event_task,sequence_count,epoch,tick,longint'($time)*1000000,origin,W,expected,actual,{W{1'b1}},result);
    endtask
    // Caller puts independently chosen payload on the opposite edge.
    // Every acceptance, first availability and response consumption is
    // witnessed on the *actual* pin sample; stable response is tested while
    // ready is held low for two sampled cycles.
    task automatic transfer(input logic[W-1:0] expected);
        longint unsigned source_tick;
        integer waited;
        bit found;
        logic[W-1:0] held;
        begin : work
            transfer_active=1;req_valid=1;rsp_ready=0;
            waited=0;found=0;
            while(!found&&waited<=32)begin
                @(posedge clk);
                if(waited==0)begin offered=offered+1;evt("OFFER",-1,0);end
                if(req_valid===1'b1&&req_ready===1'b1)begin
                    source_tick=tick;accepted=accepted+1;evt("ACCEPT",source_tick,0);found=1;
                end
                waited=waited+1;
            end
            @(negedge clk);req_valid=0;
            if(!found)begin wait_ready=wait_ready+1;issue("WAIT_READY");transfer_active=0;disable work;end
            waited=0;found=0;
            while(!found&&waited<=64)begin
                @(posedge clk);
                if(rsp_valid===1'b1)begin held=rsp_data;available=available+1;evt("AVAILABLE",source_tick,1);found=1;end
                waited=waited+1;
            end
            if(!found)begin wait_available=wait_available+1;issue("WAIT_AVAILABLE");@(negedge clk);transfer_active=0;disable work;end
            @(negedge clk);
            @(posedge clk);
            if(rsp_valid!==1'b1||rsp_data!==held)issue("RSP_UNSTABLE");
            @(negedge clk);rsp_ready=1;
            @(posedge clk);
            if(rsp_valid===1'b1&&rsp_ready===1'b1)begin
                if(rsp_data!==held)issue("RSP_UNSTABLE");
                completed=completed+1;evt("COMPLETE",source_tick,1);compare_data(source_tick,expected,rsp_data);
            end else issue("MISSING");
            @(negedge clk);rsp_ready=0;transfer_active=0;
        end
    endtask
    task automatic begin_primary();
        if(!$value$plusargs("SVUT_BLUEPRINT_RUN=%s",event_run)||
           !$value$plusargs("SVUT_BLUEPRINT_TASK=%s",event_task))$fatal(1,"known Blueprint run/task identity required");
        $display("[P08_MODE] ordered_untagged; one request/one response; Blueprint known light profile");
        $display("[SVUT_EVENTS_BEGIN_V2]");
    endtask
    task automatic end_primary();
        $display("[SVUT_EVENTS_END_V2] COUNT=%0d",sequence_count);
        $display("[P08_SUMMARY] MODE=ordered_untagged OFFERED=%0d ACCEPTED=%0d AVAILABLE=%0d COMPLETE=%0d CANCELLED=0 PENDING=%0d WAIT_READY=%0d WAIT_AVAILABLE=%0d WAIT_CONSUME=0 ERRORS=%0d",
            offered,accepted,available,completed,accepted-completed,wait_ready,wait_available,errors);
    endtask

    logic[2:0] req_addr=0;
    logic[15:0] req_wdata=0;
    logic[1:0] req_mask=0;
    wire[2:0] ram_addr;
    wire ram_read,ram_write;
    wire[15:0] ram_wdata,ram_rdata;
    wire[1:0] ram_mask;
    blueprint_external_sram dut(.clk(clk),.rst_n(rst_n),.req_valid(req_valid),.rsp_ready(rsp_ready),
        .req_addr(req_addr),.req_wdata(req_wdata),.req_mask(req_mask),.req_ready(req_ready),
        .rsp_valid(rsp_valid),.rsp_data(rsp_data),.ram_addr(ram_addr),.ram_read(ram_read),.ram_write(ram_write),
        .ram_wdata(ram_wdata),.ram_mask(ram_mask),.ram_rdata(ram_rdata));
svut_p10_sram #(.ID("p10_6ed3888d4dd4ce5581b37b09"),.NEG_EDGE(0),.ACTIVE_LOW(1),.TRACE(1),.DW(16),.AW(3),.MW(2),.DEPTH(5),.PORTS(1),.READ_LATENCY(1),.BYTE_ADDR(0),.MASK_BITS(8),.RD_COLLISION(0),.WR_COLLISION(0),.INIT_MODE(2),.INIT_VALUE(16'h1234),.RESET_MEM(0),.RESET_VALUE(16'h0000)) mem(

        .clk(clk),.rst(rst_n),.a_address(ram_addr),.a_read(ram_read),.a_write(ram_write),.a_wdata(ram_wdata),
        .a_mask(ram_mask),.a_rdata(ram_rdata),.b_address(3'b0),.b_read(1'b0),.b_write(1'b0),
        .b_wdata(16'b0),.b_mask(2'b0),.b_rdata());
    integer physical_reads=0,physical_writes=0;
    bit auxiliary_ok=0;
    always @(posedge clk)if(rst_n===1'b1)begin
        if(ram_write===1'b1)physical_writes=physical_writes+1;
        if(ram_read===1'b1)physical_reads=physical_reads+1;
        if((ram_write===1'b1||ram_read===1'b1)&&(ram_addr>=5||^ram_addr===1'bx))issue("SRAM_ADDRESS");
        if(ram_write===1'b1&&ram_read===1'b1)issue("SRAM_COLLISION");
    end
    initial begin
        start_test();begin_primary();
req_addr=3'd0;req_wdata=16'd41394;req_mask=2'd1;transfer(16'd4786);
req_addr=3'd0;req_wdata=16'd50132;req_mask=2'd2;transfer(16'd50098);
req_addr=3'd4;req_wdata=16'd30600;req_mask=2'd1;transfer(16'd4744);
req_addr=3'd2;req_wdata=16'd35243;req_mask=2'd3;transfer(16'd35243);
req_addr=3'd4;req_wdata=16'd22015;req_mask=2'd0;transfer(16'd4744);
repeat(4)@(negedge clk);auxiliary_ok=mem.finish();
if(!auxiliary_ok||physical_reads!=5||physical_writes!=5)issue("SRAM_RECEIPT");
$display("SRAM_BLUEPRINT_TRACE accepted=%0d complete=%0d writes=%0d reads=%0d",accepted,completed,physical_writes,physical_reads);
end_primary();
$display("[SVUT_OBLIGATION_V1] CH=default BEAT=0 FIELD=rsp_data REQUIRED=%0d CHECKED=%0d MISSED=%0d UNKNOWN=%0d DIFF=%0d UNREACHED=0 WAIVED=0 MASK=ffff REASON=-", 5,checked,5-checked,unknown_data,diffs);
$display("[SVUT_OBLIGATIONS_END_V1] COUNT=1");
stop_test(errors==0&&auxiliary_ok&&accepted==5&&completed==5&&checked==5&&unknown_data==0&&diffs==0);
end
endmodule
