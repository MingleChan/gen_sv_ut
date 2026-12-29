// [文件功能]: 模块 @@TOP_MODULE@@ 的标准事务对象 (dut_txn)，自动映射全部输入（rand）与输出字段，
//            内置全局递增 txn_id、时间戳及约束、拷贝、比对、格式化打印方法。
// [经典用法]: 在激励发生器中例化并 randomize() 发送至 Driver；Monitor 采样总线生成事务送往
//            RM 与 Scoreboard；亦可通过继承 dut_txn 扩展协议级高阶约束。
// [使用指南]: 1. 请在 c_user_custom 约束块中根据设计合法输入空间补充业务约束；
//            2. 若部分输出字段在特定模式下无需参与比对（掩码比对），可在 compare() 中定制。
`ifndef @@TOP_MODULE_UPPER@@_DUT_TXN_SV
`define @@TOP_MODULE_UPPER@@_DUT_TXN_SV

class dut_txn;
    static int unsigned global_id_alloc = 0;

    // Transaction Metadata
    int unsigned txn_id;
    longint unsigned svut_cycle = '1; // Zero-based monitor tick, all ones when unavailable
    // Observed monitor metadata: unknown for user-fabricated/legacy transactions.
    bit svut_observed = 0;
    longint unsigned svut_epoch;
    longint unsigned svut_time_fs;
    bit svut_has_input = 0;
    longint unsigned svut_input_tick; // Unique head within a reset epoch even if beat_valid is low
    int unsigned svut_beat;     // Zero-based position in out_lat, independent of arrival order
    realtime     timestamp;
    string       channel = "default"; // Scoreboard channel key (supports multi-output heterogeneous latency)
    int unsigned idle_cycles = 0; // Optional inter-transaction bubble cycles
    bit          beat_valid; // Monitor 采样拍标志：1=有效握手拍；0=多拍拼包中的无 vld 数据拍（仅 RM 消费）

@@IF P09_ENABLED@@@@P09_TXN_FIELDS@@
@@ENDIF@@    // Auto-Extracted DUT Input Fields (rand)
@@TXN_IN_RAND_DECLS@@

    // Auto-Extracted DUT Output Fields (non-rand)
@@TXN_OUT_DECLS@@

    // Constraints
    constraint c_default_handshake {
        // soft idle_cycles == 0;
        // idle_cycles inside {[0:16]};
@@TXN_DEFAULT_CONSTRAINTS@@
    }

    // USER_CODE_BEGIN: constraints
    constraint c_user_custom {
        // TODO [可选]: 请在此补充 @@TOP_MODULE@@ 输入信号的业务范围或对齐约束
        // 参考写法:
        // op_mode_i inside {[0:3]};
        // addr_i[1:0] == 2'b00;
    }
    // USER_CODE_END: constraints

    // Lifecycle & Randomization Hooks
    function new(string name = "dut_txn");
        txn_id    = ++global_id_alloc;
        timestamp = $realtime;
    endfunction

    // USER_CODE_BEGIN: randomize
    function void pre_randomize();
        // TODO [可选]: 可在此处根据上下文动态开关约束模式 (constraint_mode)
    endfunction

    function void post_randomize();
        timestamp = $realtime;
        // TODO [可选]: 可在此处补充 CRC/奇偶校验等非随机派生字段的自动计算
    endfunction
    // USER_CODE_END: randomize

    // Deep Copy, Compare, and String Formatting Methods (OOP Virtual)
    virtual function dut_txn clone();
        dut_txn c = new();
        c.copy(this);
        return c;
    endfunction

    virtual function void copy(dut_txn rhs);
        if (rhs == null) return;
        copy_metadata(rhs);
        copy_inputs(rhs);
        copy_outputs(rhs);
    endfunction

    function void copy_metadata(dut_txn rhs);
        this.txn_id      = rhs.txn_id;
        this.svut_cycle  = rhs.svut_cycle;
        this.svut_observed = rhs.svut_observed;
        this.svut_epoch = rhs.svut_epoch;
        this.svut_time_fs = rhs.svut_time_fs;
        this.svut_has_input = rhs.svut_has_input;
        this.svut_input_tick = rhs.svut_input_tick;
        this.svut_beat     = rhs.svut_beat;
        this.timestamp   = rhs.timestamp;
        this.channel     = rhs.channel;
        this.idle_cycles = rhs.idle_cycles;
        this.beat_valid  = rhs.beat_valid;
@@IF P09_ENABLED@@@@P09_TXN_COPY@@
@@ENDIF@@    endfunction

    function void copy_inputs(dut_txn rhs);
@@TXN_COPY_INPUTS@@
    endfunction

    function void copy_outputs(dut_txn rhs);
@@TXN_COPY_OUTPUTS@@
    endfunction

    virtual function bit compare_fields(dut_txn rhs, output int unsigned checked_cnt);
        bit all_match = 1'b1;
        checked_cnt   = 0;
        if (rhs == null) return 1'b0;
        // TODO [可选]: check_<port> 默认为 0（由 RM 置 1 开启比对）；若需自定义掩码或容差比对逻辑可在此扩展
@@TXN_COMPARE_BODY@@
        return all_match;
    endfunction

    virtual function bit compare(dut_txn rhs);
        int unsigned dummy_cnt;
        return compare_fields(rhs, dummy_cnt);
    endfunction

    virtual function string sprint_inputs();
        string s = "";
@@TXN_SPRINT_IN_BODY@@
        return s;
    endfunction

    virtual function string sprint_outputs();
        string s = "";
@@TXN_SPRINT_OUT_BODY@@
        return s;
    endfunction

    virtual function string sprint();
        return $sformatf("[txn_id=%0d @ %0t] IN:{ %s} | OUT:{ %s}",
                         txn_id, timestamp, sprint_inputs(), sprint_outputs());
    endfunction

endclass : dut_txn

@@IF COVERAGE_CAPTURE@@
// Opt-in C01/C02 side stream. Existing E03 is the independent physical
// identity stream; this class adds exact sampled pin/obligation information,
// never manufactures a DUT acceptance or a successful check.
class dut_coverage_capture;
    local static bit active=0;
    local static longint unsigned sequence_id=0;
    local static string run_id,task_id;
    static function string token(string value);
        if(value==""||value=="-")return "null";
        for(int i=0;i<value.len();i++)begin
            byte unsigned c=value[i];
            if(c<8'h21||c>8'h7e||c==8'h22||c==8'h5c)return "null";
        end
        return {"\"",value,"\""};
    endfunction
    static function string number(longint unsigned value);
        return $sformatf("%0d",value);
    endfunction
    static function void begin_capture(string run_name,string task_name);
        active=1;sequence_id=0;run_id=run_name;task_id=task_name;
        $display("[SVUT_COVERAGE_BEGIN_V1] {\"schema\":\"svut.coverage.capture.v1\",\"run_id\":%s,\"task_id\":%s,\"plan_sha256\":\"@@COVERAGE_PLAN_SHA@@\",\"mode\":\"@@COVERAGE_MODE@@\"}",
            token(run_id),token(task_id));
    endfunction
    static function void finish_capture();
        if(!active)return;
        $display("[SVUT_COVERAGE_END_V1] COUNT=%0d",sequence_id);active=0;
    endfunction
    static function string sample_values(string kind,dut_txn head,dut_txn sample);
        string value="{";
@@COVERAGE_SAMPLE_FIELDS@@        return {value,"}"};
    endfunction
    static function void record_row(string kind,string ref_seq,string domain,string channel,
                                    string epoch,string tick,string seq,string beat,string field,
                                    string state,string values);
        string row;
        if(!active)return;
        sequence_id++;
        row=$sformatf("[SVUT_COVERAGE_ROW_V1] {\"record_seq\":%0d,\"kind\":%s,\"event_seq\":%s,\"domain\":%s,\"channel\":%s,\"epoch\":%s,\"tick\":%s,\"input_seq\":%s,\"beat\":%s,\"field\":%s,\"state\":%s,\"values\":%s}",
            sequence_id,token(kind),ref_seq,domain,channel,epoch,tick,seq,beat,field,token(state),values);
        $display("%s",row);
    endfunction
    static function void event_row(longint unsigned event_seq,string kind,string domain,
        string channel,string epoch,string tick,string seq,string beat,string field,
        string state,dut_txn head,dut_txn sample);
        string values="{}";
        if(!active)return;
        case(kind)
            "OFFER","ACCEPT": values=sample_values(kind,sample,sample);
            "COMPLETE": values=sample_values(kind,head,sample);
            "CANCEL","COMPARE","EXPECT","AVAILABLE","TIMEOUT","ISSUE": ;
            default:return;
        endcase
        record_row(kind,number(event_seq),domain,channel,epoch,tick,seq,beat,field,state,values);
    endfunction
    static function void plan_row(string kind,string ch,dut_txn head,
                                  int unsigned beat,string field,string state);
        if(!active||head==null||!head.svut_observed||!head.svut_has_input)return;
        record_row(kind,"null","\"@@COVERAGE_DOMAIN@@\"",token(ch),number(head.svut_epoch),
            number(head.svut_cycle),number(head.svut_input_tick),number(beat),token(field),state,"{}");
    endfunction
    static function void reset_row();
        record_row("RESET","null","\"@@COVERAGE_DOMAIN@@\"","null","null","null","null","null","null","OK","{}");
    endfunction
    static function void generation_begin();
        record_row("GEN_BEGIN","null","null","null","null","null","null","null","null","OK","{}");
    endfunction
    static function void generated();
        record_row("GENERATED","null","null","null","null","null","null","null","null","OK","{}");
    endfunction
endclass : dut_coverage_capture
@@ENDIF@@`endif // @@TOP_MODULE_UPPER@@_DUT_TXN_SV
