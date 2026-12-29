@@IF S13_SUPPORTED@@
// Formal scenario replay, included in the real generated dut_if.
// A scenario exclusively owns all input payload pins while active.
    typedef struct packed {
        logic marker;
        logic active;
        logic reset_active;
        logic [15:0] wait_limit;
@@S13_ROW_FIELDS@@
    } s13_row_t;
    localparam int S13_WIDTH=$bits(s13_row_t);
    localparam int S13_MAX_ROWS=65536;
    logic [S13_WIDTH-1:0] s13_vectors[0:((S13_WIDTH<=4096)?S13_MAX_ROWS:1)-1];
    // Same actual generated interface task is exercised by the local
    // simulator harness and the class-based base_test path.
    function automatic logic s13_input_bit(string pin);
        case(pin)
@@S13_VALID_FIELDS@@
            default: return 1'bx;
        endcase
    endfunction
    function automatic logic s13_row_bit(s13_row_t row,string pin);
        case(pin)
@@S13_ROW_BITS@@
            default: return 1'bx;
        endcase
    endfunction
    function automatic logic s13_output_bit(string pin);
        case(pin)
@@S13_READY_FIELDS@@
            default: return 1'bx;
        endcase
    endfunction
    task automatic s13_drive(s13_row_t row);
        drv_cb.ut_drive_epoch <= ut_epoch;
        drv_cb.ut_valid_slot <= row.active;
@@S13_DRIVE_FIELDS@@
    endtask
    task automatic s13_check_actual(s13_row_t row);
        if (mon_cb.ut_enabled !== 1'b1 || mon_cb.ut_slot_active !== row.active)
            $fatal(1,"[S13] Physical drive slot/epoch mismatch");
@@S13_SAMPLE_FIELDS@@
    endtask
    task automatic s13_drain(string response_ready);
        s13_row_t row='0;
        case(response_ready)
@@S13_DRAIN_FIELDS@@
            "-": ;
            default: $fatal(1,"[S13] Unknown response ready input");
        endcase
        if (is_reset_active()) @@RST_NAME@@ = @@RST_INACTIVE_VAL@@;
        s13_drive(row);
    endtask
    // Strict text scan before readmemh: rejects truncation, missing/extra/
    // sparse rows and width overflow, even in a two-state simulator.
    task automatic s13_scan(string path,int expected_rows);
        int fd,count,got;
        string line;
        int digits=(S13_WIDTH+3)/4;
        fd=$fopen(path,"r");
        if (!fd) $fatal(1,"[S13] Unable to open actual replay data");
        count=0;
        while (!$feof(fd)) begin
            got=$fgets(line,fd);
            if (!got) break;
            if (line.len()!=digits+1 || line[digits]!=8'h0a)
                $fatal(1,"[S13] Noncanonical row width/line at %0d",count);
            for(int i=0;i<digits;i++) begin
                byte unsigned ch=line[i];
                int n;
                if (ch>=8'h30 && ch<=8'h39) n=ch-8'h30;
                else if (ch>=8'h61 && ch<=8'h66) n=ch-8'h61+10;
                else $fatal(1,"[S13] Nonhex digit at row %0d",count);
                if (i==0 && S13_WIDTH%4!=0 && n>=(1<<(S13_WIDTH%4)))
                    $fatal(1,"[S13] High bits exceed layout width");
            end
            count++;
            if (count>expected_rows) $fatal(1,"[S13] Extra vector row");
        end
        $fclose(fd);
        if (count!=expected_rows) $fatal(1,"[S13] Missing vector row: %0d expected=%0d",count,expected_rows);
    endtask
    task automatic s13_play(string path,int rows,int width,longint unsigned expected_hash,
        string request_valid,string request_ready,string response_ready,string flush_pin,
        s13_row_t request_mask,int tick_budget,output int ticks,output int accepted);
        s13_row_t row,previous;
        longint unsigned hash=64'hcbf29ce484222325;
        bit stalled,was_reset,elastic;
        int distance;
        if (S13_WIDTH>4096 || width!=S13_WIDTH || rows<1 || rows>S13_MAX_ROWS || tick_budget<rows || tick_budget>S13_MAX_ROWS)
            $fatal(1,"[S13] Vector layout/tick budget incompatible with compiled DUT");
        elastic=(request_valid!="-");
        if (elastic!=(request_ready!="-")) $fatal(1,"[S13] Partial handshake binding");
        // Runtime rescans the actual file before loading it, then checks the
        // bytes actually read into the typed memory against the host digest.
        s13_scan(path,rows);
        for(int i=0;i<rows;i++) s13_vectors[i]='x;
        $readmemh(path,s13_vectors,0,rows-1);
        for(int i=0;i<rows;i++) begin
            if (s13_vectors[i][S13_WIDTH-1]!==1'b1 || $isunknown(s13_vectors[i]))
                $fatal(1,"[S13] Missing or unknown loaded vector %0d",i);
            for(int b=0;b<S13_WIDTH;b+=8) begin
                byte unsigned v=0;
                for(int j=0;j<8;j++) if (b+j<S13_WIDTH) v[j]=s13_vectors[i][b+j];
                hash=(hash^{56'b0,v})*64'h100000001b3;
            end
        end
        if (hash!=expected_hash) $fatal(1,"[S13] Actual MEMH row digest differs");
        ticks=0;accepted=0;stalled=0;was_reset=0;previous='0;
        @(mon_cb);
        for(int i=0;i<rows;i++) begin
            row=s13_row_t'(s13_vectors[i]);
            if (was_reset && !row.reset_active && row.active)
                $fatal(1,"[S13] Reset release requires one explicit inactive recovery row");
            if (stalled && !row.reset_active &&
                ((row & request_mask)!=(previous & request_mask) || !row.active)) begin
                // A known flush signal is the only non-reset cancellation
                // exception here. Its physical meaning remains in P08 monitor.
                if (flush_pin=="-" || s13_row_bit(row,flush_pin)!==1'b1)
                    $fatal(1,"[S13] Absolute row changes blocked request without physical flush");
            end
            if (row.reset_active) begin
                if (row.active || row.wait_limit) $fatal(1,"[S13] Reset row owns stimulus");
                @@RST_NAME@@ = @@RST_ACTIVE_VAL@@;
            end else if (is_reset_active()) @@RST_NAME@@ = @@RST_INACTIVE_VAL@@;
            s13_drive(row);
            distance=0;
            do begin
                @(mon_cb);ticks++;distance++;
                if (ticks>tick_budget) $fatal(1,"[S13] Runtime tick budget exceeded");
                if (row.reset_active) begin
                    if (!is_reset_active()) $fatal(1,"[S13] Actual reset not asserted");
                    stalled=0;
                end else begin
                    s13_check_actual(row);
                    if (elastic) begin
                        logic v=s13_input_bit(request_valid);
                        logic r=s13_output_bit(request_ready);
                        if ($isunknown(v)||$isunknown(r)) $fatal(1,"[S13] Unknown actual request handshake");
                        if (v && !row.active) $fatal(1,"[S13] Valid input driven without active ownership");
                        stalled=v&&!r;
                        if (v&&r) accepted++;
                        if (row.wait_limit&&!v) $fatal(1,"[S13] Wait row lacks actual valid request");
                    end else if (row.wait_limit) $fatal(1,"[S13] Wait row on fixed latency");
                end
                // First offer is elapsed C0; ready at C0+N is legal.
                if (row.wait_limit && stalled && distance>row.wait_limit)
                    $fatal(1,"[S13] Bounded wait_ready timed out");
            end while (row.wait_limit && stalled);
            previous=row;was_reset=row.reset_active;
        end
        if (stalled) $fatal(1,"[S13] Vector file ended with blocked request");
        s13_drain(response_ready);
        $display("[SVUT_SCENARIO_V1] rows=%0d ticks=%0d accepted=%0d fnv=%016h",rows,ticks,accepted,hash);
    endtask
@@IF S05_SUPPORTED@@
    `include "dut_scenario_events.svh"
@@ENDIF@@
    task automatic s13_run_plusargs();
        string path,audit_path,layout_id,compiled_identity,request_valid,request_ready,response_ready,flush_pin;
        int rows,width,tick_budget,ticks,accepted,fd;
        longint unsigned hash;
        s13_row_t req_mask;
        if (!$value$plusargs("SVUT_SCENARIO_MEMH=%s",path) ||
            !$value$plusargs("SVUT_SCENARIO_AUDIT=%s",audit_path) ||
            !$value$plusargs("SVUT_SCENARIO_LAYOUT=%s",layout_id) ||
            !$value$plusargs("SVUT_SCENARIO_INTERFACE=%s",compiled_identity) ||
            !$value$plusargs("SVUT_SCENARIO_ROWS=%d",rows) ||
            !$value$plusargs("SVUT_SCENARIO_WIDTH=%d",width) ||
            !$value$plusargs("SVUT_SCENARIO_HASH=%h",hash) ||
            !$value$plusargs("SVUT_SCENARIO_BUDGET=%d",tick_budget) ||
            !$value$plusargs("SVUT_SCENARIO_REQ_VALID=%s",request_valid) ||
            !$value$plusargs("SVUT_SCENARIO_REQ_READY=%s",request_ready) ||
            !$value$plusargs("SVUT_SCENARIO_RSP_READY=%s",response_ready) ||
            !$value$plusargs("SVUT_SCENARIO_FLUSH=%s",flush_pin) ||
            !$value$plusargs("SVUT_SCENARIO_REQ_MASK=%h",req_mask))
            $fatal(1,"[S13] Replay requires reviewed runtime identity and metadata");
        if (compiled_identity!="@@S13_INTERFACE_SHA256@@") $fatal(1,"[S13] Compiled interface/RTL identity mismatch");
@@IF S05_SUPPORTED@@        if ($test$plusargs("SVUT_SCENARIO_PROGRAM")) begin
            s05_run(path,rows,width,hash,request_valid,request_ready,response_ready,req_mask,tick_budget,audit_path,layout_id);
            return;
        end
@@ENDIF@@@@IFNOT S05_SUPPORTED@@        if ($test$plusargs("SVUT_SCENARIO_PROGRAM"))
            $fatal(1,"[S05] Event scenario requires supported physical P08 monitor");
@@ENDIF@@        s13_play(path,rows,width,hash,request_valid,request_ready,response_ready,flush_pin,req_mask,tick_budget,ticks,accepted);
        fd=$fopen(audit_path,"w");
        if (!fd) $fatal(1,"[S13] Cannot create actual replay receipt");
        $fdisplay(fd,"{\"schema\":\"svut.scenario.run.v1\",\"layout_sha256\":\"%s\",\"runtime_fnv64\":\"%016h\",\"rows\":%0d,\"ticks\":%0d,\"accepted\":%0d}",layout_id,hash,rows,ticks,accepted);
        $fclose(fd);
    endtask
@@ENDIF@@
