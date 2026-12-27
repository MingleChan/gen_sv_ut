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
    longint unsigned svut_input_tick; // Unique head within a reset epoch even if beat_valid is low
    int unsigned svut_beat;     // Zero-based position in out_lat, independent of arrival order
    realtime     timestamp;
    string       channel = "default"; // Scoreboard channel key (supports multi-output heterogeneous latency)
    int unsigned idle_cycles = 0; // Optional inter-transaction bubble cycles
    bit          beat_valid; // Monitor 采样拍标志：1=有效握手拍；0=多拍拼包中的无 vld 数据拍（仅 RM 消费）

    // Auto-Extracted DUT Input Fields (rand)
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
        this.svut_input_tick = rhs.svut_input_tick;
        this.svut_beat     = rhs.svut_beat;
        this.timestamp   = rhs.timestamp;
        this.channel     = rhs.channel;
        this.idle_cycles = rhs.idle_cycles;
        this.beat_valid  = rhs.beat_valid;
    endfunction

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

`endif // @@TOP_MODULE_UPPER@@_DUT_TXN_SV
