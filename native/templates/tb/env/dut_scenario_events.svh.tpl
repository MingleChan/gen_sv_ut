@@IF S05_SUPPORTED@@
// S05 program VM. Only this task drives scenario pins; P08's independent
// physical monitor publishes a same-sample snapshot. No model/plan may
// invent a handshake or consume a response on the monitor's behalf.
    typedef struct packed {
        logic [7:0] op,stage;
        logic [15:0] bound,index;
        logic [31:0] target,line;
        logic [15:0] column;
    } s05_word_t;
    localparam int S05_MAX_WORDS=65536;
    localparam int S05_SET=1,S05_SEND=2,S05_AWAIT=3,S05_DELAY=4,S05_OVERRIDE=5,S05_COVER=6;
    localparam int S05_DRIVE=1,S05_ACCEPT=2,S05_COMPLETE=3;
    localparam int S07_RESOURCE=7,S07_FORK=8,S07_LANE=9,S07_JOIN=10,S07_ACQUIRE=11,S07_RELEASE=12;
    localparam int S07_LANES=16,S07_RESOURCES=32;
    int unsigned s07_capacity[0:S07_RESOURCES],s07_used[0:S07_RESOURCES];
    logic [127:0] s05_program[0:S05_MAX_WORDS-1];
    int s05_drive_heads[0:S05_MAX_WORDS],s05_accept_heads[0:S05_MAX_WORDS],s05_next_override[0:S05_MAX_WORDS-1];
    bit s05_failed=0,s05_running=0,s05_waiting=0,s05_monitor_missed=0;
    longint unsigned s05_sample_time=0,s05_sample_epoch=0,s05_sample_tick=0,s05_due_time=0;
    longint unsigned s05_drive=0,s05_accept=0,s05_complete=0,s05_cancel=0,s05_errors=0;
@@IF COVERAGE_CAPTURE@@    bit s05_coverage_started=0;
    longint unsigned s05_coverage_generated=0;
@@ENDIF@@    longint unsigned s05_ticks=0,s05_previous_drive=0,s05_previous_accept=0,s05_previous_complete=0,s05_previous_cancel=0;
    string s05_reason="OK";
    int unsigned s05_line=0,s05_column=0;
    string s05_request_valid,s05_request_ready,s05_response_valid,s05_response_ready;
    int unsigned s05_budget;

    // The real monitor calls this only after P08 cancel->accept->response.
    function automatic void s05_publish(longint unsigned stamp,longint unsigned epoch,longint unsigned physical_tick,
        longint unsigned driven,longint unsigned accepted,longint unsigned completed,longint unsigned cancelled,longint unsigned errors);
        s05_sample_epoch=epoch;s05_sample_tick=physical_tick;
        s05_drive=driven;s05_accept=accepted;s05_complete=completed;s05_cancel=cancelled;s05_errors=errors;
        s05_sample_time=stamp;
    endfunction
    // No infinite wait on a missing/suspended monitor: after the exact
    // sample edge a missing publication is a failure before another sample.
    always @(@@CLK_OPPOSITE_EDGE@@ @@CLK_NAME@@)
        if(s05_running&&s05_waiting&&s05_sample_time!=s05_due_time)s05_monitor_missed=1;

    function automatic void s05_stop(string reason);
        if(!s05_failed)begin s05_failed=1;s05_reason=reason;end
    endfunction
    function automatic longint unsigned s05_count(int stage);
        case(stage)
            S05_DRIVE: return s05_drive;
            S05_ACCEPT: return s05_accept;
            S05_COMPLETE: return s05_complete;
            default: return 0;
        endcase
    endfunction
    function automatic s13_row_t s05_actual();
        s13_row_t actual='0;
        actual.marker=1;actual.active=mon_cb.ut_slot_active;actual.reset_active=is_reset_active();
@@S05_ACTUAL_FIELDS@@
        return actual;
    endfunction

    task automatic s05_tick(s13_row_t row);
        s13_row_t actual;
        logic req_v,req_r,rsp_v,rsp_r;
        if(s05_failed)return;
        if(s05_ticks>=s05_budget)begin s05_stop("BUDGET");return;end
        s13_drive(row);
        @(mon_cb);
        s05_due_time=longint'(($realtime/1ns)*1000000.0);
        s05_waiting=1;
        // Sticky time-stamped publication handles either process scheduling
        // order at mon_cb and cannot consume the preceding edge's snapshot.
        wait(s05_sample_time==s05_due_time || s05_monitor_missed);
        s05_waiting=0;
        if(s05_monitor_missed||s05_sample_time!=s05_due_time)begin s05_stop("MONITOR_MISSING");return;end
        s05_ticks++;
        actual=s05_actual();
        req_v=s13_input_bit(s05_request_valid);req_r=s13_output_bit(s05_request_ready);
        rsp_v=s13_output_bit(s05_response_valid);rsp_r=s13_input_bit(s05_response_ready);
        $display("[S05_TICK_V1] N=%0d EPOCH=%0d TICK=%0d LINE=%0d COL=%0d DRIVE=%0d ACCEPT=%0d COMPLETE=%0d CANCEL=%0d RV=%b RR=%b OV=%b OR=%b PINS=%h",
            s05_ticks,s05_sample_epoch,s05_sample_tick,s05_line,s05_column,s05_drive,s05_accept,s05_complete,s05_cancel,
            req_v,req_r,rsp_v,rsp_r,actual);
        if(mon_cb.ut_enabled!==1'b1||actual!==row||$isunknown({req_v,req_r,rsp_v,rsp_r}))
            s05_stop("PIN_MISMATCH");
        if(s05_drive<s05_previous_drive||s05_drive>s05_previous_drive+1||
           s05_accept!=s05_previous_accept+longint'(req_v&&req_r)||
           s05_complete<s05_previous_complete||s05_complete>s05_previous_complete+1||
           s05_cancel<s05_previous_cancel||s05_complete+s05_cancel>s05_accept)
            s05_stop("COUNTER_CONTRADICTION");
        // Only P08 can validate the response identity; raw wire handshakes
        // with stale/extra tags are never promoted to completed transactions.
        if(!s05_errors&&s05_complete!=s05_previous_complete+longint'(rsp_v&&rsp_r))
            s05_stop("COUNTER_CONTRADICTION");
        if(s05_errors)s05_stop("PHYSICAL_MONITOR_ERROR");
        s05_previous_drive=s05_drive;s05_previous_accept=s05_accept;
        s05_previous_complete=s05_complete;s05_previous_cancel=s05_cancel;
    endtask

    task automatic s05_scan_program(string path,int count,longint unsigned expected_hash);
        int fd,seen,got;string line;longint unsigned hash=64'hcbf29ce484222325;
        fd=$fopen(path,"r");if(!fd)$fatal(1,"[S05] Cannot open event program");
        seen=0;
        while(!$feof(fd))begin
            got=$fgets(line,fd);if(!got)break;
            if(line.len()!=33||line[32]!=8'h0a)$fatal(1,"[S05] Program word width");
            for(int i=0;i<32;i++)begin
                byte ch=line[i];if(!((ch>=8'h30&&ch<=8'h39)||(ch>=8'h61&&ch<=8'h66)))
                    $fatal(1,"[S05] Noncanonical program token");
            end
            seen++;if(seen>count)$fatal(1,"[S05] extra program word");
        end
        $fclose(fd);if(seen!=count)$fatal(1,"[S05] missing program word");
        for(int i=0;i<count;i++)s05_program[i]='x;
        $readmemh(path,s05_program,0,count-1);
        for(int i=0;i<count;i++)begin
            if($isunknown(s05_program[i]))$fatal(1,"[S05] Unknown program word");
            for(int b=0;b<16;b++)hash=(hash^{56'b0,s05_program[i][b*8+:8]})*64'h100000001b3;
        end
        if(hash!=expected_hash)$fatal(1,"[S05] Program runtime digest differs");
    endtask
    task automatic s05_load_rows(string path,int rows,int width,longint unsigned expected_hash);
        longint unsigned hash=64'hcbf29ce484222325;
        if(S13_WIDTH>4096||width!=S13_WIDTH||rows<2||rows>S13_MAX_ROWS||rows%2)
            $fatal(1,"[S05] incompatible payload/mask layout");
        s13_scan(path,rows);
        for(int i=0;i<rows;i++)s13_vectors[i]='x;
        $readmemh(path,s13_vectors,0,rows-1);
        for(int i=0;i<rows;i++)begin
            if(s13_vectors[i][S13_WIDTH-1]!==1'b1||$isunknown(s13_vectors[i]))
                $fatal(1,"[S05] Invalid actual vector row");
            for(int b=0;b<S13_WIDTH;b+=8)begin
                byte unsigned v=0;
                for(int j=0;j<8;j++)if(b+j<S13_WIDTH)v[j]=s13_vectors[i][b+j];
                hash=(hash^{56'b0,v})*64'h100000001b3;
            end
        end
        if(hash!=expected_hash)$fatal(1,"[S05] actual payload digest differs");
    endtask

    function automatic s13_row_t s05_apply(s13_row_t state,int index);
        return (state&~s13_vectors[index+1])|(s13_vectors[index]&s13_vectors[index+1]);
    endfunction
    function automatic s13_row_t s05_override(s13_row_t state,int drive_ordinal,int accept_ordinal);
        s05_word_t item;
        int i;
        if(drive_ordinal<=S05_MAX_WORDS&&drive_ordinal>0)begin
            i=s05_drive_heads[drive_ordinal];
            while(i>=0)begin item=s05_word_t'(s05_program[i]);state=s05_apply(state,item.index);i=s05_next_override[i];end
        end
        if(accept_ordinal<=S05_MAX_WORDS&&accept_ordinal>0)begin
            i=s05_accept_heads[accept_ordinal];
            while(i>=0)begin item=s05_word_t'(s05_program[i]);state=s05_apply(state,item.index);i=s05_next_override[i];end
        end
        return state;
    endfunction
    // A parallel group contains fixed bounded lane PC ranges. All branches
    // merge disjoint physical write masks into current before one real sample.
    // The compiler rejects possible concurrent writers; resource occupancy is
    // independent and cannot authorize a second writer of a P08 request.
    task automatic s07_group(input int fork_pc,input int program_words,input s13_row_t request_mask,
        inout s13_row_t current,output int join_pc);
        int lane_pc[0:S07_LANES-1],lane_end[0:S07_LANES-1];
        int lane_wait[0:S07_LANES-1],lane_elapsed[0:S07_LANES-1];
        int unsigned held[0:S07_LANES-1][0:S07_RESOURCES];
        longint unsigned before_drive[0:S07_LANES-1],before_accept[0:S07_LANES-1];
        s05_word_t entry,item;
        int count,cursor,steps=0,primary;
        bit progress,resources_only,done;
        entry=s05_word_t'(s05_program[fork_pc]);
        join_pc=int'(entry.target);count=int'(entry.index);
        if(join_pc<=fork_pc||join_pc>=program_words||count<2||count>S07_LANES)
            $fatal(1,"[S07] invalid join range");
        cursor=fork_pc+1;
        for(int lane=0;lane<count;lane++)begin
            entry=s05_word_t'(s05_program[cursor]);
            if(entry.op!=S07_LANE||entry.index!=lane||int'(entry.target)<=cursor+1||entry.target>join_pc)
                $fatal(1,"[S07] invalid lane range");
            lane_pc[lane]=cursor+1;lane_end[lane]=int'(entry.target);cursor=lane_end[lane];
            lane_wait[lane]=0;lane_elapsed[lane]=0;
            for(int r=0;r<=S07_RESOURCES;r++)held[lane][r]=0;
        end
        entry=s05_word_t'(s05_program[join_pc]);
        if(cursor!=join_pc||entry.op!=S07_JOIN||entry.target!=fork_pc)$fatal(1,"[S07] join identity mismatch");
        for(int r=0;r<=S07_RESOURCES;r++)
            if(s07_used[r]!=0)$fatal(1,"[S07] resource leaked across group");
        while(!s05_failed)begin
            // Deterministic zero-time fixed point. Each PC progresses
            // strictly forward, even when a same-edge RELEASE wakes an
            // earlier lane; no forked simulator process races a pin write.
            progress=1;
            while(progress&&!s05_failed)begin
                progress=0;
                for(int lane=0;lane<count&&!s05_failed;lane++)begin
                    if(lane_pc[lane]>=lane_end[lane])continue;
                    item=s05_word_t'(s05_program[lane_pc[lane]]);
                    if(lane_wait[lane]&&lane_wait[lane]!=S07_ACQUIRE)continue;
                    s05_line=item.line;s05_column=item.column;
                    if(lane_wait[lane]==0)begin
                        lane_elapsed[lane]=0;steps++;
                        if(steps>2*program_words)begin s05_stop("ACTION_BUDGET");break;end
                    end
                    case(item.op)
                        S05_SET: begin current=s05_apply(current,item.index);lane_pc[lane]++;progress=1;end
                        S05_SEND: begin
                            before_drive[lane]=s05_drive;before_accept[lane]=s05_accept;
                            current=s05_apply(current,item.index);
                            current=s05_override(current,int'(s05_drive+1),int'(s05_accept+1));
@@IF COVERAGE_CAPTURE@@                            s05_coverage_generated++;
@@ENDIF@@                            lane_wait[lane]=S05_SEND;progress=1;
                        end
                        S05_AWAIT: begin
                            if(s05_count(item.stage)>=item.target)lane_pc[lane]++;
                            else lane_wait[lane]=S05_AWAIT;
                            progress=1;
                        end
                        S05_DELAY: begin lane_wait[lane]=S05_DELAY;progress=1;end
                        S07_ACQUIRE: begin
                            if(item.index<1||item.index>S07_RESOURCES||item.target<1||
                               item.target>s07_capacity[item.index])begin s05_stop("RESOURCE_INVALID");break;end
                            if(s07_used[item.index]<=s07_capacity[item.index]-item.target)begin
                                held[lane][item.index]+=item.target;s07_used[item.index]+=item.target;
                                $display("[S07_RESOURCE_V1] N=%0d LANE=%0d ID=%0d ACTION=ACQUIRE UNITS=%0d USED=%0d LINE=%0d COL=%0d",
                                    s05_ticks,lane,item.index,item.target,s07_used[item.index],item.line,item.column);
                                lane_wait[lane]=0;lane_pc[lane]++;progress=1;
                            end else lane_wait[lane]=S07_ACQUIRE;
                        end
                        S07_RELEASE: begin
                            if(item.index<1||item.index>S07_RESOURCES||item.target<1||
                               item.target>held[lane][item.index]||item.target>s07_used[item.index])begin
                                s05_stop("RESOURCE_INVALID");break;
                            end
                            held[lane][item.index]-=item.target;s07_used[item.index]-=item.target;
                            $display("[S07_RESOURCE_V1] N=%0d LANE=%0d ID=%0d ACTION=RELEASE UNITS=%0d USED=%0d LINE=%0d COL=%0d",
                                s05_ticks,lane,item.index,item.target,s07_used[item.index],item.line,item.column);
                            lane_pc[lane]++;progress=1;
                        end
                        default:s05_stop("BAD_LANE_OPCODE");
                    endcase
                end
            end
            if(s05_failed)break;
            primary=-1;resources_only=1;
            for(int lane=0;lane<count;lane++)if(lane_pc[lane]<lane_end[lane])begin
                if(primary<0)primary=lane;
                if(lane_wait[lane]!=S07_ACQUIRE)resources_only=0;
            end
            if(primary<0)begin
                for(int r=0;r<=S07_RESOURCES;r++)if(s07_used[r])s05_stop("RESOURCE_LEAK");
                break;
            end
            item=s05_word_t'(s05_program[lane_pc[primary]]);s05_line=item.line;s05_column=item.column;
            if(resources_only)begin s05_stop("RESOURCE_DEADLOCK");break;end
            // RELEASEs in this zero-time fixed point have already happened;
            // a blocked acquisition may consume only its declared samples.
            for(int lane=0;lane<count&&!s05_failed;lane++)if(lane_wait[lane]==S07_ACQUIRE)begin
                item=s05_word_t'(s05_program[lane_pc[lane]]);
                if(lane_elapsed[lane]>=item.bound)begin s05_line=item.line;s05_column=item.column;s05_stop("RESOURCE_TIMEOUT");end
            end
            if(s05_failed)break;
            // The physical tick and sticky P08 publication are the same
            // accepted S05 implementation, once per merged group sample.
            s05_tick(current);
            if(s05_failed)break;
            for(int lane=0;lane<count&&!s05_failed;lane++)if(lane_wait[lane])begin
                item=s05_word_t'(s05_program[lane_pc[lane]]);done=0;
                case(lane_wait[lane])
                    S05_SEND: begin
                        done=s05_accept==before_accept[lane]+1;
                        if(done)begin
                            if(s05_drive!=before_drive[lane]+1)begin
                                s05_line=item.line;s05_column=item.column;s05_stop("COUNTER_CONTRADICTION");
                            end
                            current=current&~request_mask;current.active=0;current.marker=1;
                        end else if(lane_elapsed[lane]>=item.bound)begin
                            s05_line=item.line;s05_column=item.column;s05_stop("WAIT_READY_TIMEOUT");
                        end
                    end
                    S05_AWAIT: begin
                        done=s05_count(item.stage)>=item.target;
                        if(!done&&lane_elapsed[lane]>=item.bound)begin
                            s05_line=item.line;s05_column=item.column;
                            case(item.stage)
                                S05_DRIVE:s05_stop("WAIT_DRIVE_TIMEOUT");
                                S05_ACCEPT:s05_stop("WAIT_ACCEPT_TIMEOUT");
                                S05_COMPLETE:s05_stop("WAIT_COMPLETE_TIMEOUT");
                                default:s05_stop("BAD_STAGE");
                            endcase
                        end
                    end
                    S05_DELAY:done=lane_elapsed[lane]+1>=item.bound;
                    S07_ACQUIRE: ; // Revisit after RELEASEs at next fixed point.
                    default:s05_stop("BAD_LANE_OPCODE");
                endcase
                if(done)begin lane_pc[lane]++;lane_wait[lane]=0;lane_elapsed[lane]=0;end
                else lane_elapsed[lane]++;
            end
        end
    endtask

    task automatic s05_run(string path,int rows,int width,longint unsigned vector_hash,
        string request_valid,string request_ready,string response_ready,s13_row_t request_mask,int tick_budget,
        string audit_path,string layout_id);
        string program_path,program_id,response_valid,state;
        longint unsigned program_hash;
        int program_words,fd,sends=0;
        s13_row_t current='0;
        s05_word_t item;
        if(!$value$plusargs("SVUT_SCENARIO_PROGRAM=%s",program_path)||
           !$value$plusargs("SVUT_SCENARIO_PROGRAM_ID=%s",program_id)||
           !$value$plusargs("SVUT_SCENARIO_PROGRAM_WORDS=%d",program_words)||
           !$value$plusargs("SVUT_SCENARIO_PROGRAM_HASH=%h",program_hash)||
           !$value$plusargs("SVUT_SCENARIO_RSP_VALID=%s",response_valid))
            $fatal(1,"[S05] missing reviewed program metadata");
        if(program_words<1||program_words>S05_MAX_WORDS||tick_budget<1||tick_budget>S05_MAX_WORDS||
           request_valid=="-"||request_ready=="-"||response_ready=="-"||response_valid=="-")
            $fatal(1,"[S05] invalid event VM metadata");
        $display("[SVUT_S05_BEGIN_V1] LAYOUT=%s PROGRAM=%s",layout_id,program_id);
        s05_scan_program(program_path,program_words,program_hash);s05_load_rows(path,rows,width,vector_hash);
        for(int i=0;i<=S05_MAX_WORDS;i++)begin s05_drive_heads[i]=-1;s05_accept_heads[i]=-1;end
        for(int i=0;i<=S07_RESOURCES;i++)begin s07_capacity[i]=0;s07_used[i]=0;end
        for(int i=program_words-1;i>=0;i--)begin
            item=s05_word_t'(s05_program[i]);
            if(item.op<S05_SET||item.op>S07_RELEASE||item.stage>3||item.line==0||item.column==0)
                $fatal(1,"[S05] invalid instruction");
            if(item.op==S05_SEND||item.op==S05_SET||item.op==S05_OVERRIDE)begin
                if((int'(item.index)+1)>=rows||item.index%2)$fatal(1,"[S05] invalid payload reference");
            end
            if(item.op==S07_RESOURCE)begin
                if(item.index<1||item.index>S07_RESOURCES||item.target<1||item.target>65535||s07_capacity[item.index])
                    $fatal(1,"[S07] invalid resource declaration");
                s07_capacity[item.index]=item.target;
            end
            if(item.op==S05_SEND)sends++;
            if(item.op==S05_OVERRIDE)begin
                if(item.target<1||item.target>S05_MAX_WORDS)$fatal(1,"[S05] invalid override ordinal");
                if(item.stage==S05_DRIVE)begin s05_next_override[i]=s05_drive_heads[item.target];s05_drive_heads[item.target]=i;end
                else if(item.stage==S05_ACCEPT)begin s05_next_override[i]=s05_accept_heads[item.target];s05_accept_heads[item.target]=i;end
                else $fatal(1,"[S05] invalid override stage");
            end
        end
        if(!sends)$fatal(1,"[S05] no physical send");
        s05_request_valid=request_valid;s05_request_ready=request_ready;
        s05_response_valid=response_valid;s05_response_ready=response_ready;s05_budget=tick_budget;
        current.marker=1;
        // First drive uses the same clocking-block ownership as S13.
        s05_running=1;
@@IF COVERAGE_CAPTURE@@        s05_coverage_started=1;s05_coverage_generated=0;
@@ENDIF@@        @(mon_cb);
        for(int pc=0;pc<program_words&&!s05_failed;pc++)begin
            longint unsigned before_drive,before_accept;
            int join_pc;
            item=s05_word_t'(s05_program[pc]);s05_line=item.line;s05_column=item.column;
            case(item.op)
                S05_SET: current=s05_apply(current,item.index);
                S05_SEND: begin
                    before_drive=s05_drive;before_accept=s05_accept;
                    current=s05_apply(current,item.index);
                    current=s05_override(current,int'(before_drive+1),int'(before_accept+1));
@@IF COVERAGE_CAPTURE@@                    s05_coverage_generated++;
@@ENDIF@@                    // The complete row is immutable while READY stalls.
                    for(int elapsed=0;!s05_failed;elapsed++)begin
                        s05_tick(current);
                        if(s05_failed)break;
                        if(s05_accept==before_accept+1)break;
                        if(elapsed>=item.bound)begin s05_stop("WAIT_READY_TIMEOUT");break;end
                    end
                    if(!s05_failed)begin
                        if(s05_drive!=before_drive+1||s05_accept!=before_accept+1)s05_stop("COUNTER_CONTRADICTION");
                        current=current&~request_mask;current.active=0;current.marker=1;
                    end
                end
                S05_AWAIT: begin
                    for(int elapsed=0;s05_count(item.stage)<item.target&&!s05_failed;elapsed++)begin
                        s05_tick(current);
                        if(s05_failed||s05_count(item.stage)>=item.target)break;
                        if(elapsed>=item.bound)begin
                            case(item.stage)
                                S05_DRIVE:s05_stop("WAIT_DRIVE_TIMEOUT");
                                S05_ACCEPT:s05_stop("WAIT_ACCEPT_TIMEOUT");
                                S05_COMPLETE:s05_stop("WAIT_COMPLETE_TIMEOUT");
                                default:s05_stop("BAD_STAGE");
                            endcase
                        end
                    end
                end
                S05_DELAY: for(int n=0;n<item.bound&&!s05_failed;n++)s05_tick(current);
                S05_OVERRIDE,S05_COVER,S07_RESOURCE: ; // declarations, no fictitious physical tick
                S07_FORK:begin
                    s07_group(pc,program_words,request_mask,current,join_pc);
                    if(!s05_failed)begin
                        item=s05_word_t'(s05_program[join_pc]);s05_line=item.line;s05_column=item.column;pc=join_pc;
                    end
                end
                default:s05_stop("BAD_OPCODE");
            endcase
        end
        // A successful plan must actually consume or cancel every accepted
        // operation. Never turn a "last request sent" into completion.
        if(!s05_failed)begin
            while(s05_accept>s05_complete+s05_cancel&&!s05_failed)s05_tick(current);
            if(s05_drive!=sends||s05_accept!=sends||s05_accept!=s05_complete+s05_cancel)
                s05_stop("PLAN_INCOMPLETE");
        end
        // On success release the exclusive owner with valid=0. On failure no
        // additional drive/sample; base_test closes the original prefix.
        if(!s05_failed)s13_drain(response_ready);
        s05_running=0;
        if(s05_failed)state="FAIL";else state="COMPLETE";
        $display("[SVUT_S05_STOP_V1] LAYOUT=%s PROGRAM=%s STATE=%s REASON=%s TICKS=%0d DRIVE=%0d ACCEPT=%0d COMPLETE=%0d CANCEL=%0d LINE=%0d COL=%0d",
            layout_id,program_id,state,s05_reason,s05_ticks,s05_drive,s05_accept,s05_complete,s05_cancel,s05_line,s05_column);
        fd=$fopen(audit_path,"w");if(!fd)$fatal(1,"[S05] cannot create actual event receipt");
        $fdisplay(fd,"{\"schema\":\"svut.scenario.run.v2\",\"layout_sha256\":\"%s\",\"program_sha256\":\"%s\",\"runtime_fnv64\":\"%016h\",\"program_fnv64\":\"%016h\",\"rows\":%0d,\"ticks\":%0d,\"state\":\"%s\",\"reason\":\"%s\",\"drive\":%0d,\"accepted\":%0d,\"completed\":%0d,\"cancelled\":%0d,\"line\":%0d,\"column\":%0d}",
            layout_id,program_id,vector_hash,program_hash,rows,s05_ticks,state,s05_reason,
            s05_drive,s05_accept,s05_complete,s05_cancel,s05_line,s05_column);
        $fclose(fd);
    endtask
@@ENDIF@@
