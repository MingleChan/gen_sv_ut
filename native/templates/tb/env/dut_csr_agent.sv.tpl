// P09 generated, pure SystemVerilog control master plus independent physical
// observer and CSR shadow. One control transaction outstanding, one phase at
// a time. The data-plane gate never derives its expected state from DUT reads.
module dut_csr_agent(
    input logic clock,reset_active,
    input logic [63:0] epoch,
    input logic phase_start,
    input logic [63:0] phase_epoch,
    input int unsigned phase_index,
    input logic data_accept,data_complete,
    output wire phase_ready,
    output logic phase_done=0,failed=0,
    output wire [@@P09_SNAPSHOT_W@@-1:0] snapshot,
    output logic [63:0] snapshot_epoch=0,version=0,tick=0,
    output wire receipt_ok,
    output logic [63:0] control_started=0,control_completed=0,control_cancelled=0,control_errors=0,data_accepted=0,
@@P09_BUS_PORTS@@
);
    localparam int ADDR_W=@@P09_ADDR_W@@, DATA_W=@@P09_DATA_W@@, REG_COUNT=@@P09_REGS@@;
    localparam int PHASES=@@P09_PHASES@@, TIMEOUT=@@P09_TIMEOUT@@, EFFECT_DELAY=@@P09_DELAY@@;
    localparam int EXPECTED_DATA=@@P09_EXPECTED_DATA@@,EXPECTED_CMD=@@P09_EXPECTED_CMD@@;

@@P09_ROM@@

    // Shadow is updated only by independent observed physical completion.
    logic [DATA_W-1:0] shadow[0:REG_COUNT-1];
    for(genvar g=0;g<REG_COUNT;g++)begin : export_shadow
        assign snapshot[g*DATA_W +: DATA_W]=shadow[g];
    end

    int unsigned phase=0,ordinal=0,next_phase=0,phase_data_seen=0,phase_response_seen=0;
    // Source-of-truth counts from the physical data-plane wires. The global
    // accepted count remains the P09/E01 receipt denominator; actual responses
    // and cancelled pending requests cannot be substituted for accepted data.
    logic [63:0] data_completed=0,data_cancelled=0;
    int unsigned command_ticks=0,remaining_effect=0;
    logic phase_live=0,started=0,pending_effect=0;
    logic [63:0] observed_epoch=0,last_completed_epoch=0;
    logic [DATA_W-1:0] pending_value;
    int unsigned pending_reg=0;
    logic reported=0,abort_latched=0;
    assign phase_ready=!reset_active&&!failed&&phase_live&&
        observed_epoch===epoch&&snapshot_epoch===epoch&&
        !pending_effect&&(ordinal==phase_commands(phase))&&
        phase_data_seen<phase_data(phase);

    // Only the physical monitor changes shadow, counters and failure state.
    function automatic void issue(input string kind);
        control_errors=control_errors+1; failed=1;
        $display("[SVUT_P09_ISSUE_V1] ID=@@P09_ID@@ KIND=%s TICK=%0d",kind,tick);
    endfunction

    function automatic logic [DATA_W-1:0] expected_write(input int unsigned r,
        input logic [DATA_W-1:0] data,input logic [DATA_W/8-1:0] strobe);
        logic [DATA_W-1:0] byte_mask,write_mask,clear_mask;
        byte_mask='0;
        for(integer b=0;b<DATA_W/8;b++) if(strobe[b]===1'b1)byte_mask[b*8+:8]=8'hff;
        write_mask=reg_rw(r)&byte_mask;clear_mask=reg_w1c(r)&byte_mask;
        return ((shadow[r]&~write_mask)|(data&write_mask)) & ~(data&clear_mask);
    endfunction

    // Called exclusively for an actual accepted bus response. A successful
    // response does not itself assert the data-ready gate; declared effect
    // latency and all preceding independent commands must be satisfied.
@@IFNOT S11_ENABLED@@    task automatic complete_response(input logic ok,input logic [DATA_W-1:0] actual);
      begin : retire_response
        int unsigned r;
        r=cmd_reg(phase,ordinal);
        if(!started)begin issue("RESPONSE_WITHOUT_COMMAND");disable retire_response;end
        control_completed=control_completed+1;started=0;
        if(ok!==1'b1)begin issue("RESPONSE_ERROR_OR_UNKNOWN");disable retire_response;end
        if(failed)disable retire_response;
        if(cmd_write(phase,ordinal))begin
            pending_value=expected_write(r,cmd_data(phase,ordinal),cmd_strobe(phase,ordinal));
            pending_reg=r;
            if(EFFECT_DELAY==0)begin shadow[r]=pending_value;version=version+1;ordinal=ordinal+1;end
            else begin pending_effect=1;remaining_effect=EFFECT_DELAY;end
        end else begin
            if((^actual)===1'bx||actual!==shadow[r])begin
                $display("P09 read mismatch address=%h EXP=%h ACT=%h",reg_addr(r),shadow[r],actual);
                issue("READ_MISMATCH");disable retire_response;
            end
            ordinal=ordinal+1;
        end
        command_ticks=0;
      end
    endtask
@@ENDIF@@@@IF S11_ENABLED@@    task automatic complete_response(input logic [1:0] response,input logic [DATA_W-1:0] actual,
        input logic physical_write,input logic [ADDR_W-1:0] physical_address,
        input logic [DATA_W-1:0] physical_data,input logic [DATA_W/8-1:0] physical_strobe);
      begin : retire_response
        int unsigned r;
        string actual_op;
        r=cmd_reg(phase,ordinal);
        if(!started)begin issue("RESPONSE_WITHOUT_COMMAND");disable retire_response;end
        if(physical_write===1'b1)actual_op="WRITE";
        else if(physical_write===1'b0)actual_op="READ";
        else actual_op="UNKNOWN";
        // Exactly the accepted response edge; address/data/strobe are
        // physical pins or the independent accepted AW/W/AR snapshots.
        // A known error is deliberately expected ONLY by an illegal ROM
        // operation. Its read payload has no architectural value.
        $display("[SVUT_S11_OP_V1] ID=@@P09_ID@@ EPOCH=%0d PHASE=%0d ORD=%0d TICK=%0d OP=%s ADDR=%h STROBE=%h DATA=%h RESP=%b READ=%h",
            epoch,phase,ordinal,tick,actual_op,
            physical_address,physical_strobe,physical_data,
@@IF P09_APB@@            response[0],
@@ENDIF@@@@IF P09_AXI@@            response,
@@ENDIF@@            (physical_write===1'b1)?{DATA_W{1'b0}}:actual);
        control_completed=control_completed+1;started=0;
        if(response!==cmd_response(phase,ordinal))begin
            issue("S11_EXPECTED_RESPONSE_MISMATCH");disable retire_response;
        end
        if(failed)disable retire_response;
        if(cmd_illegal(phase,ordinal))begin
            // Even a matching error write cannot update the shadow.
            ordinal=ordinal+1;command_ticks=0;disable retire_response;
        end
        if(cmd_write(phase,ordinal))begin
            pending_value=expected_write(r,cmd_data(phase,ordinal),cmd_strobe(phase,ordinal));
            pending_reg=r;
            if(EFFECT_DELAY==0)begin shadow[r]=pending_value;version=version+1;ordinal=ordinal+1;end
            else begin pending_effect=1;remaining_effect=EFFECT_DELAY;end
        end else begin
            // Compare the returned *preclear* value first. Never clear a
            // register on an offered/stalled/failed/reset-cancelled read.
            if((^actual)===1'bx||actual!==shadow[r])begin
                $display("P09 S11 read mismatch address=%h EXP=%h ACT=%h",reg_addr(r),shadow[r],actual);
                issue("READ_MISMATCH");disable retire_response;
            end
            pending_value=shadow[r]&~reg_rc(r);pending_reg=r;
            if(pending_value===shadow[r])ordinal=ordinal+1;
            else if(EFFECT_DELAY==0)begin shadow[r]=pending_value;version=version+1;ordinal=ordinal+1;end
            else begin pending_effect=1;remaining_effect=EFFECT_DELAY;end
        end
        command_ticks=0;
      end
    endtask
@@ENDIF@@
    // Driver state. The monitor never reads these registers when deciding
    // whether a physical transaction was accepted, held stable or applied.
    localparam int D_IDLE=0,D_START=1,D_SETUP=2,D_ACCESS=3,D_AWW=4,D_B=5,D_AR=6,D_R=7,D_WAIT=8;
    int unsigned d_state=D_IDLE,d_phase=0,d_ordinal=0,d_wait=0,d_rsp_wait=0;
    bit d_aw=0,d_w=0;
    wire driving=!reset_active&&!abort_latched;
    // Failure discovered at the sampling edge never withdraws a physical
    // transfer in that edge's active scheduling region. Block the next
    // physical edge after the opposite-edge latch.
    always @(@@CLK_OPPOSITE_EDGE@@ clock) abort_latched <= failed;
@@IFNOT S11_ENABLED@@    wire [ADDR_W-1:0] d_addr=reg_addr(cmd_reg(d_phase,d_ordinal));
@@ENDIF@@@@IF S11_ENABLED@@    wire [ADDR_W-1:0] d_addr=cmd_address(d_phase,d_ordinal);
@@ENDIF@@    wire [DATA_W-1:0] d_data=cmd_data(d_phase,d_ordinal);
    wire d_write=cmd_write(d_phase,d_ordinal);

@@IF P09_APB@@
    assign psel=driving&&(d_state==D_SETUP||d_state==D_ACCESS);
    assign penable=driving&&(d_state==D_ACCESS);
    assign pwrite=psel&&d_write;
    assign paddr=psel?d_addr:'0;
    assign pwdata=psel&&d_write?d_data:'0;
    assign pstrb=psel&&d_write?cmd_strobe(d_phase,d_ordinal):'0;
@@IF P09_PPROT@@    assign pprot='0;
@@ENDIF@@@@ENDIF@@@@IF P09_AXI@@
    assign awvalid=driving&&d_state==D_AWW&&!d_aw&&d_wait>=cmd_aw_delay(d_phase,d_ordinal);
    assign awaddr=awvalid?d_addr:'0;
    assign wvalid=driving&&d_state==D_AWW&&!d_w&&d_wait>=cmd_w_delay(d_phase,d_ordinal);
    assign wdata=wvalid?d_data:'0;
    assign wstrb=wvalid?cmd_strobe(d_phase,d_ordinal):'0;
    assign bready=driving&&d_state==D_B&&d_rsp_wait>=cmd_stall(d_phase,d_ordinal);
    assign arvalid=driving&&d_state==D_AR;
    assign araddr=arvalid?d_addr:'0;
    assign rready=driving&&d_state==D_R&&d_rsp_wait>=cmd_stall(d_phase,d_ordinal);
@@IF P09_AWPROT@@    assign awprot='0;
@@ENDIF@@@@IF P09_ARPROT@@    assign arprot='0;
@@ENDIF@@@@ENDIF@@

    always @(@@CLK_EDGE@@ clock or posedge reset_active) begin
        if(reset_active)begin d_state<=D_IDLE;d_wait<=0;d_rsp_wait<=0;d_aw<=0;d_w<=0;end
        else if(failed)d_state<=D_IDLE;
        else case(d_state)
            D_IDLE: if(phase_start && phase_epoch===epoch)begin d_phase<=phase_index;d_ordinal<=0;d_state<=D_START;end
            D_START: begin
                d_wait<=0;d_rsp_wait<=0;d_aw<=0;d_w<=0;
@@IF P09_APB@@                d_state<=D_SETUP;
@@ENDIF@@@@IF P09_AXI@@                d_state<=d_write?D_AWW:D_AR;
@@ENDIF@@            end
@@IF P09_APB@@
            D_SETUP: d_state<=D_ACCESS;
            D_ACCESS: if(pready===1'b1)d_state<=D_WAIT;
@@ENDIF@@@@IF P09_AXI@@
            D_AWW: begin
                d_wait<=d_wait+1;
                if(awvalid===1'b1&&awready===1'b1)d_aw<=1;
                if(wvalid===1'b1&&wready===1'b1)d_w<=1;
                if((d_aw||(awvalid===1'b1&&awready===1'b1)) &&
                   (d_w||(wvalid===1'b1&&wready===1'b1)))begin d_state<=D_B;d_rsp_wait<=0;end
            end
            D_B: if(bvalid===1'b1)begin
                if(bready===1'b1)d_state<=D_WAIT;else d_rsp_wait<=d_rsp_wait+1;
            end
            D_AR: if(arready===1'b1)begin d_state<=D_R;d_rsp_wait<=0;end
            D_R: if(rvalid===1'b1)begin
                if(rready===1'b1)d_state<=D_WAIT;else d_rsp_wait<=d_rsp_wait+1;
            end
@@ENDIF@@
            D_WAIT: if(ordinal>d_ordinal)begin
                if(d_ordinal+1==phase_commands(d_phase))d_state<=D_IDLE;
                else begin d_ordinal<=d_ordinal+1;d_state<=D_START;end
            end
            default: d_state<=D_IDLE;
        endcase
    end

@@IF P09_AXI@@
    bit m_aw=0,m_w=0,m_ar=0,m_aw_hold=0,m_w_hold=0,m_ar_hold=0,m_b_hold=0,m_r_hold=0;
    logic [1:0] held_b,held_r;
    logic [DATA_W-1:0] held_rdata;
@@IF S11_ENABLED@@    logic [ADDR_W-1:0] actual_awaddr,actual_araddr;
    logic [DATA_W-1:0] actual_wdata;
    logic [DATA_W/8-1:0] actual_wstrb;
@@ENDIF@@    task automatic clear_bus();
        m_aw=0;m_w=0;m_ar=0;m_aw_hold=0;m_w_hold=0;m_ar_hold=0;m_b_hold=0;m_r_hold=0;
@@IF S11_ENABLED@@        actual_awaddr='x;actual_araddr='x;actual_wdata='x;actual_wstrb='x;
@@ENDIF@@    endtask
@@ENDIF@@

    initial begin
        for(integer i=0;i<REG_COUNT;i++)shadow[i]=reg_reset(i);
        $display("[SVUT_P09_BEGIN_V1] ID=@@P09_ID@@ KIND=@@P09_KIND@@");
    end

    // Independent observer samples the actual physical wires at the declared
    // edge. Driver and observer state are disjoint. A response only retires
    // the exact current ROM operation, never a software-only offered item.
    always @(@@CLK_EDGE@@ clock or posedge reset_active) begin : observer
        logic [ADDR_W-1:0] expected_addr;
        logic [DATA_W-1:0] expected_data;
        logic [DATA_W/8-1:0] expected_strobe;
        bit expected_write;
        if(reset_active)begin
            if(started)control_cancelled=control_cancelled+1;
            if(phase_data_seen>phase_response_seen)begin
                data_cancelled=data_cancelled+(phase_data_seen-phase_response_seen);
                // A reset between declared phases is allowed after physical
                // drain. An unplanned reset that cancels a declared data
                // operation cannot silently promote the incomplete phase or
                // replay already accepted data as complete.
                issue("DATA_CANCELLED_BY_RESET");
            end
            started=0;pending_effect=0;remaining_effect=0;phase_live=0;phase_done=0;
            command_ticks=0;phase_data_seen=0;phase_response_seen=0;version=0;snapshot_epoch=0;observed_epoch=0;
@@IF P09_AXI@@            clear_bus();
@@ENDIF@@            for(integer i=0;i<REG_COUNT;i++)shadow[i]=reg_reset(i);
        end else begin
            tick=tick+1;
            if(phase_start===1'b1)begin
                if(phase_epoch!==epoch||phase_live||started||pending_effect||phase_index!=next_phase||phase_index>=PHASES||
                   (phase_index!=0&&phase_needs_reset(phase_index)!=0&&epoch===last_completed_epoch))
                    issue("PHASE_ORDER");
                else if(!failed)begin
                    phase=phase_index;phase_live=1;phase_done=0;ordinal=0;phase_data_seen=0;phase_response_seen=0;
                    observed_epoch=epoch;snapshot_epoch=epoch;command_ticks=0;
@@IF P09_AXI@@                    clear_bus();
@@ENDIF@@                end
            end
            if(phase_live&&observed_epoch!==epoch)issue("STALE_EPOCH");
            // Gate uses the pre-edge state, not a same-edge later commit.
            if(data_accept===1'b1)begin
                data_accepted=data_accepted+1;
                if(!phase_ready)issue("DATA_BEFORE_COMMIT");
                else phase_data_seen=phase_data_seen+1;
            end else if(data_accept!==1'b0)issue("UNKNOWN_DATA_ACCEPT");
            // ACCEPT precedes COMPLETE for a legal same-edge transfer. Unlike
            // a software wait_drain(), this gate independently observes the
            // physical response handshake even in a hand-written testcase.
            if(data_complete===1'b1)begin
                data_completed=data_completed+1;
                if(!phase_live||observed_epoch!==epoch||phase_response_seen>=phase_data_seen)
                    issue("DATA_RESPONSE_WITHOUT_ACCEPT");
                else phase_response_seen=phase_response_seen+1;
            end else if(data_complete!==1'b0)issue("UNKNOWN_DATA_COMPLETE");
            if(phase_live&&!failed&&phase_data_seen==phase_data(phase)&&
               phase_response_seen==phase_data_seen)begin
                phase_done=1;phase_live=0;next_phase=next_phase+1;last_completed_epoch=epoch;
            end
            if(pending_effect&&!failed)begin
                if(remaining_effect==1)begin
                    shadow[pending_reg]=pending_value;version=version+1;ordinal=ordinal+1;
                    pending_effect=0;remaining_effect=0;command_ticks=0;
                end else remaining_effect=remaining_effect-1;
            end
            if(phase_live&&!pending_effect&&ordinal<phase_commands(phase)&&!failed)begin
                command_ticks=command_ticks+1;
                if(command_ticks>TIMEOUT)issue("CONTROL_TIMEOUT");
@@IFNOT S11_ENABLED@@                expected_addr=reg_addr(cmd_reg(phase,ordinal));expected_data=cmd_data(phase,ordinal);
@@ENDIF@@@@IF S11_ENABLED@@                expected_addr=cmd_address(phase,ordinal);expected_data=cmd_data(phase,ordinal);
@@ENDIF@@                expected_strobe=cmd_strobe(phase,ordinal);expected_write=cmd_write(phase,ordinal);
@@IF P09_APB@@
                if(!started)begin
                    if(psel===1'b1)begin
                        started=1;control_started=control_started+1;
                        if(penable!==1'b0)issue("APB_SETUP");
                        if(paddr!==expected_addr||pwrite!==expected_write||
                           pstrb!==(expected_write?expected_strobe:'0)||
                           (expected_write&&pwdata!==expected_data))issue("APB_SETUP_PAYLOAD");
                    end else if(psel!==1'b0||penable!==1'b0)issue("APB_UNKNOWN_CONTROL");
                end else begin
                    if(psel!==1'b1||penable!==1'b1||paddr!==expected_addr||pwrite!==expected_write||
                       pstrb!==(expected_write?expected_strobe:'0)||
                       (expected_write&&pwdata!==expected_data))issue("APB_ACCESS_HOLD");
                    if(psel===1'b1&&penable===1'b1&&pready===1'b1)
@@IFNOT S11_ENABLED@@                        complete_response(pslverr===1'b0,prdata);
@@ENDIF@@@@IF S11_ENABLED@@                        complete_response({1'b0,pslverr},prdata,pwrite,paddr,
                            (pwrite===1'b1)?pwdata:{DATA_W{1'b0}},pstrb);
@@ENDIF@@                    else if(pready!==1'b0)issue("APB_UNKNOWN_READY");
                end
@@ENDIF@@@@IF P09_AXI@@
                if(expected_write)begin
                    if(!started&&(awvalid===1'b1||wvalid===1'b1))begin started=1;control_started=control_started+1;end
                    // Response cannot be offered before BOTH independent
                    // channels handshook on earlier edges.
                    if((m_b_hold&&bvalid!==1'b1)||(bvalid===1'b1&&(!m_aw||!m_w)))issue("AXI_B_EARLY_OR_WITHDRAWN");
                    if(bvalid===1'b1)begin
                        if(m_b_hold&&bresp!==held_b)issue("AXI_B_HOLD");
                        if((^bresp)===1'bx)issue("AXI_B_UNKNOWN");
@@IFNOT S11_ENABLED@@                        if(bready===1'b1)begin complete_response(bresp===2'b00,'0);clear_bus();end
@@ENDIF@@@@IF S11_ENABLED@@                        if(bready===1'b1)begin complete_response(bresp,'0,1'b1,actual_awaddr,actual_wdata,actual_wstrb);clear_bus();end
@@ENDIF@@                        else begin m_b_hold=1;held_b=bresp;if(bready!==1'b0)issue("AXI_BREADY_UNKNOWN");end
                    end else if(bvalid!==1'b0)issue("AXI_BVALID_UNKNOWN");
                    if(m_aw_hold&&awvalid!==1'b1)issue("AXI_AW_WITHDRAWN");
                    if(awvalid===1'b1)begin
                        if(m_aw||awaddr!==expected_addr)issue("AXI_AW_PAYLOAD");
@@IFNOT S11_ENABLED@@                        if(awready===1'b1)begin m_aw=1;m_aw_hold=0;end
@@ENDIF@@@@IF S11_ENABLED@@                        if(awready===1'b1)begin m_aw=1;m_aw_hold=0;actual_awaddr=awaddr;end
@@ENDIF@@                        else begin m_aw_hold=1;if(awready!==1'b0)issue("AXI_AWREADY_UNKNOWN");end
                    end else if(awvalid!==1'b0)issue("AXI_AWVALID_UNKNOWN");
                    if(m_w_hold&&wvalid!==1'b1)issue("AXI_W_WITHDRAWN");
                    if(wvalid===1'b1)begin
                        if(m_w||wdata!==expected_data||wstrb!==expected_strobe)issue("AXI_W_PAYLOAD");
@@IFNOT S11_ENABLED@@                        if(wready===1'b1)begin m_w=1;m_w_hold=0;end
@@ENDIF@@@@IF S11_ENABLED@@                        if(wready===1'b1)begin m_w=1;m_w_hold=0;actual_wdata=wdata;actual_wstrb=wstrb;end
@@ENDIF@@                        else begin m_w_hold=1;if(wready!==1'b0)issue("AXI_WREADY_UNKNOWN");end
                    end else if(wvalid!==1'b0)issue("AXI_WVALID_UNKNOWN");
                    if(arvalid!==1'b0||rvalid===1'b1)issue("AXI_UNEXPECTED_READ");
                end else begin
                    if(!started&&arvalid===1'b1)begin started=1;control_started=control_started+1;end
                    if((m_r_hold&&rvalid!==1'b1)||(rvalid===1'b1&&!m_ar))issue("AXI_R_EARLY_OR_WITHDRAWN");
                    if(rvalid===1'b1)begin
                        if(m_r_hold&&(rresp!==held_r||rdata!==held_rdata))issue("AXI_R_HOLD");
                        if((^rresp)===1'bx)issue("AXI_R_UNKNOWN");
@@IFNOT S11_ENABLED@@                        if(rready===1'b1)begin complete_response(rresp===2'b00,rdata);clear_bus();end
@@ENDIF@@@@IF S11_ENABLED@@                        if(rready===1'b1)begin complete_response(rresp,rdata,1'b0,actual_araddr,'0,'0);clear_bus();end
@@ENDIF@@                        else begin m_r_hold=1;held_r=rresp;held_rdata=rdata;if(rready!==1'b0)issue("AXI_RREADY_UNKNOWN");end
                    end else if(rvalid!==1'b0)issue("AXI_RVALID_UNKNOWN");
                    if(m_ar_hold&&arvalid!==1'b1)issue("AXI_AR_WITHDRAWN");
                    if(arvalid===1'b1)begin
                        if(m_ar||araddr!==expected_addr)issue("AXI_AR_PAYLOAD");
@@IFNOT S11_ENABLED@@                        if(arready===1'b1)begin m_ar=1;m_ar_hold=0;end
@@ENDIF@@@@IF S11_ENABLED@@                        if(arready===1'b1)begin m_ar=1;m_ar_hold=0;actual_araddr=araddr;end
@@ENDIF@@                        else begin m_ar_hold=1;if(arready!==1'b0)issue("AXI_ARREADY_UNKNOWN");end
                    end else if(arvalid!==1'b0)issue("AXI_ARVALID_UNKNOWN");
                    if(awvalid!==1'b0||wvalid!==1'b0||bvalid===1'b1)issue("AXI_UNEXPECTED_WRITE");
                end
@@ENDIF@@
            end else if(!failed)begin
                // No response from old or completed control work may be
                // silently treated as a present command.
@@IF P09_APB@@                if(psel!==1'b0||penable!==1'b0)issue("APB_UNEXPECTED_TRANSFER");
@@ENDIF@@@@IF P09_AXI@@                if(awvalid!==1'b0||wvalid!==1'b0||arvalid!==1'b0||bvalid===1'b1||rvalid===1'b1)
                    issue("AXI_UNEXPECTED_TRANSFER");
@@ENDIF@@            end
        end
    end

    assign receipt_ok=!failed&&!started&&!pending_effect&&!phase_live&&next_phase==PHASES&&
        control_started==control_completed+control_cancelled&&
        control_completed>=EXPECTED_CMD&&data_accepted==EXPECTED_DATA&&
        data_completed==EXPECTED_DATA&&data_cancelled==0&&control_errors==0;
    function automatic bit report_ok();
        return receipt_ok===1'b1;
    endfunction
    function automatic void report_receipt();
        logic [63:0] remaining;
        if(!reported)begin
        reported=1;
        if(!report_ok()&&!failed)issue("INCOMPLETE_PLAN");
        remaining=control_started-control_completed-control_cancelled;
        $display("[SVUT_P09_SUMMARY_V1] ID=@@P09_ID@@ KIND=@@P09_KIND@@ TICKS=%0d STARTED=%0d COMPLETED=%0d CANCELLED=%0d PENDING=%0d ERRORS=%0d DATA=%0d",
            tick,control_started,control_completed,control_cancelled,remaining,control_errors,data_accepted);
        end
    endfunction
endmodule
