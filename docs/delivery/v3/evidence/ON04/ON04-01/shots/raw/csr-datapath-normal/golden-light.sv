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
localparam integer W=8;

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

    logic[7:0] req_data=0;
    wire psel,penable,pwrite,pready,pslverr;
    wire[31:0] paddr,pwdata,prdata;
    wire[3:0] pstrb;
    logic phase_start=0;
    integer unsigned phase_index=0;
    wire phase_ready,phase_done,failed,receipt_ok;
    wire[31:0] snapshot;
    wire[63:0] snapshot_epoch,version,control_started,control_completed,control_cancelled,control_errors,data_accepted;
    blueprint_csr_datapath dut(.clk(clk),.rst_n(rst_n),
        .req_valid(req_valid),.rsp_ready(rsp_ready),.req_data(req_data),
        .req_ready(req_ready),.rsp_valid(rsp_valid),.rsp_data(rsp_data),
        .psel(psel),.penable(penable),.pwrite(pwrite),.paddr(paddr),.pwdata(pwdata),.pstrb(pstrb),
        .pready(pready),.pslverr(pslverr),.prdata(prdata));
    dut_csr_agent agent(.clock(clk),.reset_active(!rst_n),.epoch(epoch),.phase_start(phase_start),
        .phase_epoch(epoch),.phase_index(phase_index),.data_accept(req_valid&&req_ready),
        .data_complete(rsp_valid&&rsp_ready),.phase_ready(phase_ready),.phase_done(phase_done),
        .failed(failed),.snapshot(snapshot),.snapshot_epoch(snapshot_epoch),.version(version),
        .receipt_ok(receipt_ok),.control_started(control_started),.control_completed(control_completed),
        .control_cancelled(control_cancelled),.control_errors(control_errors),.data_accepted(data_accepted),
        .psel(psel),.penable(penable),.pwrite(pwrite),.paddr(paddr),.pwdata(pwdata),.pstrb(pstrb),
        .pready(pready),.pslverr(pslverr),.prdata(prdata));
    integer i;
    bit control_ok=1;
    task automatic start_phase(input integer index,input logic[31:0] expected);
        phase_index=index;phase_start=1;
        @(negedge clk);phase_start=0;
        i=0;while(!phase_ready&&!failed&&i<800)begin @(negedge clk);i=i+1;end
        if(!phase_ready||failed||snapshot_epoch!==epoch||snapshot!==expected)begin
            issue("CSR_EFFECT");control_ok=0;
        end
    endtask
    initial begin
        start_test();begin_primary();
if(control_ok)begin start_phase(0,32'd5959732);
if(control_ok)begin req_data=8'd3;transfer(8'd55);end
if(control_ok)begin req_data=8'd8;transfer(8'd60);end
if(control_ok&&!phase_done)begin issue("CSR_DRAIN");control_ok=0;end end
if(control_ok)begin rst_n=0;epoch=epoch+1;repeat(3)@(negedge clk);rst_n=1;@(negedge clk);end
if(control_ok)begin start_phase(1,32'd5963529);
if(control_ok)begin req_data=8'd2;transfer(8'd11);end
if(control_ok&&!phase_done)begin issue("CSR_DRAIN");control_ok=0;end end
repeat(4)@(negedge clk);agent.report_receipt();
if(!receipt_ok||control_started!=8||control_completed!=8||control_cancelled!=0||control_errors!=0||data_accepted!=3)issue("CSR_RECEIPT");
$display("CSR_BLUEPRINT_TRACE accepted=%0d complete=%0d commands=%0d",accepted,completed,control_completed);
end_primary();
$display("[SVUT_OBLIGATION_V1] CH=default BEAT=0 FIELD=rsp_data REQUIRED=%0d CHECKED=%0d MISSED=%0d UNKNOWN=%0d DIFF=%0d UNREACHED=0 WAIVED=0 MASK=ff REASON=-", 3,checked,3-checked,unknown_data,diffs);
$display("[SVUT_OBLIGATIONS_END_V1] COUNT=1");
stop_test(errors==0&&control_ok&&accepted==3&&completed==3&&checked==3&&unknown_data==0&&diffs==0);
end
endmodule
