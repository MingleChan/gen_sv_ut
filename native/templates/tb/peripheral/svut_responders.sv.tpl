// P10 canonical pure-SystemVerilog peripheral library. Modules own their
// response pins; no class framework, global random state or DUT code sharing.
// The top-level receipt gate invokes every finish() before terminal verdict.
`ifndef SVUT_P10_RESPONDERS_SV
`define SVUT_P10_RESPONDERS_SV
`define SVUT_P10_COMMON(TYPE) \
    longint unsigned ticks=0, started=0, completed=0, cancelled=0, errors=0; \
    int unsigned trace_rows=0; \
    initial $display("[SVUT_P10_BEGIN_V1] ID=%s KIND=%s",ID,TYPE); \
    task automatic fault(input string kind,input string port_name); \
        errors++; \
        $display("[SVUT_P10_ISSUE_V1] ID=%s KIND=%s PORT=%s TICK=%0d",ID,kind,port_name,ticks); \
    endtask \
    task automatic transaction_trace(input string op,input string port_name,input string address_bits, \
            input string mask_bits,input string data_bits,input string status); \
        if(TRACE && trace_rows<100000) begin \
            trace_rows++; \
            $display("[SVUT_P10_TXN_V1] ID=%s TICK=%0d OP=%s PORT=%s ADDR=%s MASK=%s DATA=%s STATUS=%s", \
                ID,ticks,op,port_name,address_bits,mask_bits,data_bits,status); \
        end \
        if(TRACE && trace_rows==100000) begin \
            trace_rows++; $display("[P10_TRACE_TRUNCATED] ID=%s CAP=100000",ID); \
        end \
    endtask \
    function automatic bit finish(); \
        longint unsigned pending; \
        pending=started-completed-cancelled; \
        $display("[SVUT_P10_SUMMARY_V1] ID=%s KIND=%s TICKS=%0d STARTED=%0d COMPLETED=%0d CANCELLED=%0d PENDING=%0d ERRORS=%0d", \
            ID,TYPE,ticks,started,completed,cancelled,pending,errors); \
        return ticks!=0 && completed!=0 && pending==0 && errors==0; \
    endfunction

module svut_p10_sram #(
    parameter ID="p10_memory",
    parameter bit NEG_EDGE=0, ACTIVE_LOW=1, TRACE=0,
    parameter int DW=16, AW=3, MW=2, DEPTH=5, PORTS=1,
    parameter int READ_LATENCY=1, MASK_BITS=8,
    parameter bit BYTE_ADDR=0,
    // 0 read-first; 1 write-first; 2 no-change; 3 reject collision.
    parameter int RD_COLLISION=0,
    // 0 reject same-address writes; 1 A wins; 2 B wins; 3 merge disjoint masks.
    parameter int WR_COLLISION=0,
    // Initialize once: 0 X/uninitialized, 1 zero, 2 fixed, 3 snapshot image.
    parameter int INIT_MODE=0,
    parameter logic [DW-1:0] INIT_VALUE='0,
    parameter logic [DEPTH*DW-1:0] INIT_IMAGE='0,
    // Reset: 0 preserve memory; 1 clear; 2 restore initial snapshot.
    parameter int RESET_MEM=0,
    parameter logic [DW-1:0] RESET_VALUE='0
)(
    input logic clk,rst,
    input logic [AW-1:0] a_address,b_address,
    input logic a_read,a_write,b_read,b_write,
    input logic [DW-1:0] a_wdata,b_wdata,
    input logic [MW-1:0] a_mask,b_mask,
    output wire [DW-1:0] a_rdata,b_rdata
);
    `SVUT_P10_COMMON("SRAM")
    localparam int UNIT=BYTE_ADDR?(DW/8):1;
    localparam int PIPE=READ_LATENCY>1?READ_LATENCY-1:1;
    wire sampled_clk=NEG_EDGE?~clk:clk;
    wire reset_active=ACTIVE_LOW?(rst===1'b0):(rst===1'b1);
    wire reset_released=ACTIVE_LOW?(rst===1'b1):(rst===1'b0);
    logic [DW-1:0] mem [0:DEPTH-1];
    logic [DW-1:0] qa=RESET_VALUE,qb=RESET_VALUE;
    bit [PIPE-1:0] pa_valid='0,pb_valid='0,pa_hold='0,pb_hold='0;
    logic [DW-1:0] pa_data[0:PIPE-1],pb_data[0:PIPE-1];

    function automatic logic [DW-1:0] initial_word(input int index);
        case(INIT_MODE)
            1: return '0;
            2: return INIT_VALUE;
            3: return INIT_IMAGE[index*DW+:DW];
            default: return 'x;
        endcase
    endfunction
    function automatic int addr_fault(input logic [AW-1:0] addr);
        logic [63:0] full;
        if($isunknown(addr))return 1;
        full=64'($unsigned(addr));
        if((full%UNIT)!=0)return 2;
        if((full/UNIT)>=64'($unsigned(DEPTH)))return 3;
        return 0;
    endfunction
    function automatic int unsigned index_of(input logic [AW-1:0] addr);
        // Called ONLY after addr_fault==0. No untrusted narrowing/truncation.
        return int'(64'($unsigned(addr))/UNIT);
    endfunction
    function automatic logic [DW-1:0] masked(input logic [DW-1:0] old_word,data,
                                             input logic [MW-1:0] mask);
        logic [DW-1:0] word_value;
        word_value=old_word;
        for(int lane=0;lane<MW;lane++)
            if(mask[lane]===1'b1) word_value[lane*MASK_BITS+:MASK_BITS]=data[lane*MASK_BITS+:MASK_BITS];
        return word_value;
    endfunction
    function automatic bit active_data_known(input logic [DW-1:0] data,input logic [MW-1:0] mask);
        for(int lane=0;lane<MW;lane++)
            if(mask[lane]===1'b1 && $isunknown(data[lane*MASK_BITS+:MASK_BITS]))return 0;
        return 1;
    endfunction
    task automatic report_addr(input int code,input string port_name);
        case(code)
            1:fault("ADDRESS_X",port_name);
            2:fault("ADDRESS_ALIGN",port_name);
            3:fault("ADDRESS_OOB",port_name);
        endcase
    endtask
    generate if(READ_LATENCY==0) begin : comb_read
        // Combinational read observes current storage, never aliases invalid
        // addresses. The write-first mode reflects new memory after the edge.
        assign a_rdata=!reset_released?RESET_VALUE:
            (a_read===1'b1 && addr_fault(a_address)==0)?mem[index_of(a_address)]:'x;
        assign b_rdata=!reset_released?RESET_VALUE:
            (PORTS==2 && b_read===1'b1 && addr_fault(b_address)==0)?mem[index_of(b_address)]:'x;
    end else begin : sync_read
        assign a_rdata=qa;assign b_rdata=qb;
    end endgenerate
    initial begin
        if(DW<=0||AW<=0||AW>64||MW<=0||DEPTH<=0||PORTS<1||PORTS>2||
           MASK_BITS*MW!=DW||READ_LATENCY<0||(BYTE_ADDR&&(DW%8!=0))||
           (READ_LATENCY==0&&RD_COLLISION!=1&&RD_COLLISION!=3))
            $fatal(1,"Invalid P10 SRAM parameters");
        for(int i=0;i<DEPTH;i++)begin
            mem[i]=initial_word(i);
            if((ACTIVE_LOW?(rst===1'b0):(rst===1'b1))&&RESET_MEM==1)mem[i]='0;
        end
    end
    task automatic flush_reads();
        for(int i=0;i<PIPE;i++)begin
            if(pa_valid[i])cancelled++;
            if(pb_valid[i])cancelled++;
        end
        pa_valid='0;pb_valid='0;pa_hold='0;pb_hold='0;
        qa<=RESET_VALUE;qb<=RESET_VALUE;
    endtask
    always @(posedge sampled_clk or posedge reset_active) begin : run_sram
        bit ar,aw,br,bw,coll_a,coll_b,hold_a,hold_b,lost_a,lost_b;
        int unsigned ai,bi;
        int af,bf;
        logic [DW-1:0] old_a,old_b,new_a,new_b,ra,rb;
        if(reset_active)begin
            flush_reads();
            if(RESET_MEM!=0)
                for(int i=0;i<DEPTH;i++)mem[i]<=RESET_MEM==1?'0:initial_word(i);
        end else begin
            ticks++;
            if(!reset_released)begin fault("RESET_X","LINK");flush_reads();end
            else begin
                // Retire synchronous pipeline before allocating new reads.
                if(READ_LATENCY>1)begin
                    if(pa_valid[PIPE-1])begin
                        if(!pa_hold[PIPE-1])qa<=pa_data[PIPE-1];
                        completed++;
                        if(pa_hold[PIPE-1])transaction_trace("READ_DONE","A","-","-",$sformatf("%b",qa),"NO_CHANGE");
                        else transaction_trace("READ_DONE","A","-","-",$sformatf("%b",pa_data[PIPE-1]),"OK");
                    end
                    if(pb_valid[PIPE-1])begin
                        if(!pb_hold[PIPE-1])qb<=pb_data[PIPE-1];
                        completed++;
                        if(pb_hold[PIPE-1])transaction_trace("READ_DONE","B","-","-",$sformatf("%b",qb),"NO_CHANGE");
                        else transaction_trace("READ_DONE","B","-","-",$sformatf("%b",pb_data[PIPE-1]),"OK");
                    end
                    for(int i=PIPE-1;i>0;i--)begin
                        pa_valid[i]=pa_valid[i-1];pa_hold[i]=pa_hold[i-1];pa_data[i]=pa_data[i-1];
                        pb_valid[i]=pb_valid[i-1];pb_hold[i]=pb_hold[i-1];pb_data[i]=pb_data[i-1];
                    end
                    pa_valid[0]=0;pb_valid[0]=0;
                end
                ar=a_read===1'b1;aw=a_write===1'b1;
                br=PORTS==2&&b_read===1'b1;bw=PORTS==2&&b_write===1'b1;
                ai=0;bi=0;
                if($isunknown(a_read)||$isunknown(a_write))begin fault("CONTROL_X","A");ar=0;aw=0;end
                if(PORTS==2&&($isunknown(b_read)||$isunknown(b_write)))begin fault("CONTROL_X","B");br=0;bw=0;end
                if(ar||aw)begin af=addr_fault(a_address);if(af!=0)begin report_addr(af,"A");ar=0;aw=0;end else ai=index_of(a_address);end
                if(br||bw)begin bf=addr_fault(b_address);if(bf!=0)begin report_addr(bf,"B");br=0;bw=0;end else bi=index_of(b_address);end
                if(aw)begin
                    if($isunknown(a_mask))begin fault("MASK_X","A");aw=0;end
                    else if(!active_data_known(a_wdata,a_mask))begin fault("WRITE_DATA_X","A");aw=0;end
                end
                if(bw)begin
                    if($isunknown(b_mask))begin fault("MASK_X","B");bw=0;end
                    else if(!active_data_known(b_wdata,b_mask))begin fault("WRITE_DATA_X","B");bw=0;end
                end
                // Resolve same-address dual writes BEFORE any storage change.
                lost_a=0;lost_b=0;
                if(aw&&bw&&ai==bi)begin
                    // An all-zero mask is a legal no-op, not a conflict.
                    if(a_mask!='0&&b_mask!='0)begin
                        case(WR_COLLISION)
                            1:begin bw=0;lost_b=1;end
                            2:begin aw=0;lost_a=1;end
                            3:if((a_mask&b_mask)!='0)begin fault("WRITE_COLLISION","LINK");aw=0;bw=0;end
                            default:begin fault("WRITE_COLLISION","LINK");aw=0;bw=0;end
                        endcase
                    end
                end
                // Read/write collision rules apply to active write lanes.
                coll_a=ar&&((aw&&a_mask!='0)||(bw&&ai==bi&&b_mask!='0));
                coll_b=br&&((bw&&b_mask!='0)||(aw&&ai==bi&&a_mask!='0));
                if(RD_COLLISION==3)begin
                    if(coll_a)begin fault("READ_WRITE_COLLISION","A");ar=0;aw=0;if(ai==bi)bw=0;end
                    if(coll_b)begin fault("READ_WRITE_COLLISION","B");br=0;bw=0;if(ai==bi)aw=0;end
                end
                old_a='x;old_b='x;
                if(ar||aw)old_a=mem[ai];
                if(br||bw)old_b=mem[bi];
                new_a=old_a;new_b=old_b;
                if(aw)new_a=masked(old_a,a_wdata,a_mask);
                if(bw)new_b=masked(old_b,b_wdata,b_mask);
                if(aw&&bw&&ai==bi)begin new_a=masked(new_a,b_wdata,b_mask);new_b=new_a;end
                ra=old_a;rb=old_b;hold_a=0;hold_b=0;
                if(ar&&RD_COLLISION==1)begin
                    if(aw)ra=new_a;if(bw&&ai==bi)ra=new_b;
                end
                if(br&&RD_COLLISION==1)begin
                    if(bw)rb=new_b;if(aw&&ai==bi)rb=new_a;
                end
                if(RD_COLLISION==2)begin hold_a=coll_a;hold_b=coll_b;end
                if(lost_a)begin started++;cancelled++;transaction_trace("WRITE","A",$sformatf("%b",a_address),$sformatf("%b",a_mask),$sformatf("%b",a_wdata),"CANCELLED");end
                if(lost_b)begin started++;cancelled++;transaction_trace("WRITE","B",$sformatf("%b",b_address),$sformatf("%b",b_mask),$sformatf("%b",b_wdata),"CANCELLED");end
                if(aw)begin
                    mem[ai]<=new_a;started++;completed++;
                    transaction_trace("WRITE","A",$sformatf("%b",a_address),$sformatf("%b",a_mask),$sformatf("%b",a_wdata),"OK");
                end
                if(bw)begin
                    if(!aw||ai!=bi)mem[bi]<=new_b;
                    started++;completed++;transaction_trace("WRITE","B",$sformatf("%b",b_address),$sformatf("%b",b_mask),$sformatf("%b",b_wdata),"OK");
                end
                if(ar)begin
                    started++;
                    if(hold_a)transaction_trace("READ","A",$sformatf("%b",a_address),"-","-","NO_CHANGE");
                    else transaction_trace("READ","A",$sformatf("%b",a_address),"-",$sformatf("%b",ra),"OK");
                    if(READ_LATENCY>1)begin pa_valid[0]=1;pa_hold[0]=hold_a;pa_data[0]=ra;end
                    else begin completed++;if(READ_LATENCY==1&&!hold_a)qa<=ra;end
                end
                if(br)begin
                    started++;
                    if(hold_b)transaction_trace("READ","B",$sformatf("%b",b_address),"-","-","NO_CHANGE");
                    else transaction_trace("READ","B",$sformatf("%b",b_address),"-",$sformatf("%b",rb),"OK");
                    if(READ_LATENCY>1)begin pb_valid[0]=1;pb_hold[0]=hold_b;pb_data[0]=rb;end
                    else begin completed++;if(READ_LATENCY==1&&!hold_b)qb<=rb;end
                end
            end
        end
    end
endmodule

module svut_p10_req_ack #(
    parameter ID="p10_ack",
    parameter bit NEG_EDGE=0,ACTIVE_LOW=1,TRACE=0,PULSE=0,
    parameter int LATENCY=2,TIMEOUT=8
)(
    input logic clk,rst,req,cancel,
    output logic ack=0
);
    `SVUT_P10_COMMON("REQ_ACK")
    wire sampled_clk=NEG_EDGE?~clk:clk;
    wire reset_active=ACTIVE_LOW?(rst===1'b0):(rst===1'b1);
    wire reset_released=ACTIVE_LOW?(rst===1'b1):(rst===1'b0);
    // 0 idle, 1 pending response, 2 level-ack wait release, 3 block until low.
    int unsigned state=0,age=0;
    bit prev_req=0;
    task automatic abort_pending();
        if(state==1||state==2)begin cancelled++;transaction_trace("CANCEL","LINK","-","-","-","RESET_OR_CANCEL");end
        state=0;age=0;ack<=0;
    endtask
    initial if(LATENCY<1||TIMEOUT<LATENCY)$fatal(1,"Invalid P10 ReqAck parameters");
    always @(posedge sampled_clk or posedge reset_active) begin
        if(reset_active)begin abort_pending();prev_req=0;end
        else begin
            ticks++;
            if(!reset_released)begin fault("RESET_X","LINK");abort_pending();end
            else if($isunknown(req)||$isunknown(cancel))begin fault("CONTROL_X","LINK");abort_pending();state=3;end
            else if(cancel===1'b1)begin
                abort_pending();if(req===1'b1)state=3;
            end else begin
                case(state)
                    0:if(req===1'b1)begin
                        if(PULSE&&prev_req)begin fault("REPEATED_REQUEST","LINK");state=3;end
                        else begin
                            started++;age=0;state=1;
                            if(LATENCY==1)ack<=1;
                            transaction_trace("REQUEST","LINK","-","-","-","OK");
                        end
                    end
                    1:begin
                        age++;
                        if(!PULSE&&req!==1'b1)begin fault("EARLY_DROP","LINK");abort_pending();end
                        else begin
                            if(PULSE&&req===1'b1)fault("REPEATED_REQUEST","LINK");
                            // Complete on actual sampled ACK, not the NBA
                            // which merely scheduled a response for next edge.
                            if(ack===1'b1)begin
                                transaction_trace("ACK","LINK","-","-","-","OK");
                                if(PULSE)begin completed++;ack<=0;end
                                age=0;state=PULSE?0:2;
                            end else if(age>=TIMEOUT)begin fault("RESPONSE_TIMEOUT","LINK");abort_pending();state=3;end
                            else if(age>=LATENCY-1)ack<=1;
                        end
                    end
                    2:begin
                        if(req===1'b0)begin
                            completed++;transaction_trace("RELEASE","LINK","-","-","-","OK");
                            state=0;age=0;ack<=0;
                        end else begin
                            age++;if(age>=TIMEOUT)begin fault("RELEASE_TIMEOUT","LINK");abort_pending();state=3;end
                        end
                    end
                    3:if(req===1'b0)begin state=0;age=0;ack<=0;end
                    default:begin fault("STATE_INVALID","LINK");abort_pending();end
                endcase
            end
            prev_req=(req===1'b1);
        end
    end
endmodule

module svut_p10_sink #(
    parameter ID="p10_sink",
    parameter bit NEG_EDGE=0,ACTIVE_LOW=1,TRACE=0,RESTART_RNG=1,
    parameter int DW=8,STALL_PPM=500000,MAX_STALL=8,
    parameter logic [63:0] SEED=64'd1
)(
    input logic clk,rst,valid,
    input logic [DW-1:0] payload,
    output wire ready
);
    `SVUT_P10_COMMON("SINK")
    wire sampled_clk=NEG_EDGE?~clk:clk;
    wire reset_active=ACTIVE_LOW?(rst===1'b0):(rst===1'b1);
    wire reset_released=ACTIVE_LOW?(rst===1'b1):(rst===1'b0);
    logic ready_raw=1;
    assign ready=reset_released&&(MAX_STALL==0||ready_raw);
    logic [63:0] rng=SEED;
    logic [DW-1:0] held_payload;
    bit held=0;
    int unsigned stalls=0;
    task automatic cancel_held();
        if(held)begin cancelled++;transaction_trace("CANCEL","LINK","-","-",$sformatf("%b",held_payload),"RESET_OR_DROP");end
        held=0;stalls=0;ready_raw<=1;
    endtask
    initial if(DW<=0||STALL_PPM<0||STALL_PPM>1000000||MAX_STALL<0)$fatal(1,"Invalid P10 Sink parameters");
    always @(posedge sampled_clk or posedge reset_active) begin
        if(reset_active)begin cancel_held();if(RESTART_RNG)rng=SEED;end
        else begin
            ticks++;
            if(!reset_released)begin fault("RESET_X","LINK");cancel_held();end
            else begin
                if($isunknown(valid))begin fault("CONTROL_X","LINK");cancel_held();end
                else begin
                    if(held&&valid!==1'b1)begin fault("VALID_HOLD","LINK");cancel_held();end
                    if(valid===1'b1)begin
                        if($isunknown(payload))fault("DATA_X","LINK");
                        if(held&&payload!==held_payload)fault("DATA_STABLE","LINK");
                        if(!held)begin started++;held_payload=payload;end
                        if(ready===1'b1)begin
                            completed++;held=0;stalls=0;
                            transaction_trace("CONSUME","LINK","-","-",$sformatf("%b",payload),"OK");
                        end else begin
                            held=1;stalls++;
                            if(stalls>MAX_STALL)fault("STALL_BOUND","LINK");
                            transaction_trace("STALL","LINK","-","-",$sformatf("%b",payload),"WAIT");
                        end
                    end else stalls=0;
                end
                // Independent exact 64-bit LCG wrapping arithmetic. Global
                // $urandom cannot affect this stream, including seed zero.
                rng=rng*64'd6364136223846793005+64'd1442695040888963407;
                ready_raw<=MAX_STALL==0||stalls>=MAX_STALL||((rng>>32)%64'd1000000)>=64'($unsigned(STALL_PPM));
            end
        end
    end
endmodule

`undef SVUT_P10_COMMON
`endif
