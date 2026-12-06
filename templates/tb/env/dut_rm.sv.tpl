// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的面向对象参考模型库 (dut_rm)，提供抽象基类 dut_rm_base
//            及 3 种开箱即用的典型检测模板子类：
//              1) dut_rm_comb       : 当拍检测模板（0-cycle 组合逻辑立即输出）
//              2) dut_rm_pipe       : 隔拍/固定延时模板（N-cycle 流水线，支持全局 Stall 冻结）
//              3) dut_rm_multicycle : 多拍输入共同计算模板（K 拍累加/拼包/滑窗，支持复位清缓存）
// [经典用法]: 不同 TC 可在 build() 中通过 env.set_rm(...) 动态注入不同 RM 子类实例，或继承上述
//            模板类重写 calc_expected() / calc_multicycle() 填入黄金参考算法（或调用 DPI-C）。
// [使用指南]: 请根据 @@TOP_MODULE@@ 的实际延时特性选择对应模板类，并在下方 TODO 标记处实现期望值计算。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_RM_SV
`define @@TOP_MODULE_UPPER@@_DUT_RM_SV

// -----------------------------------------------------------------------------
// Abstract Reference Model Base Class
// -----------------------------------------------------------------------------
class dut_rm_base;
    string               name;
    dut_vif_t            vif;
    dut_logger           log;
    mailbox #(dut_txn)   in_mbx;
    mailbox #(dut_txn)   exp_mbx;
    int unsigned         produced_cnt = 0;

    function new(string name = "dut_rm_base");
        this.name = name;
    endfunction

    virtual function void bind_channels(
        dut_vif_t          vif,
        mailbox #(dut_txn) in_mbx,
        mailbox #(dut_txn) exp_mbx,
        dut_logger         log
    );
        this.vif     = vif;
        this.in_mbx  = in_mbx;
        this.exp_mbx = exp_mbx;
        this.log     = log;
    endfunction

    // Reset hook invoked by dut_env::on_reset()
    virtual function void on_reset();
        dut_txn dummy;
        while (in_mbx != null && in_mbx.try_get(dummy)) begin end
        log.info(name, "Reference Model base input queue flushed on reset.");
    endfunction

    // Initialize expected transaction preserving input stimulus snapshot & txn_id
    virtual function dut_txn init_exp_from_in(dut_txn in_txn);
        dut_txn exp_txn = in_txn.clone();
@@RM_DEFAULT_CALC_BODY@@
        return exp_txn;
    endfunction

    // Core single-transaction golden calculation (override in subclasses or edit here)
    virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);
        exp_txn = init_exp_from_in(in_txn);
        // TODO [必改]: 请在此处填入 @@TOP_MODULE@@ 的单笔黄金算法逻辑（或调用 dut_pkg 中的 DPI-C 函数）
        // 提示: 1) 如需临时屏蔽某无关输出字段比对，可设置 exp_txn.check_<port> = 1'b0;
        //       2) 多输出不同延迟场景下，可克隆多份 exp_txn 分别设置 exp_txn.channel = "ch_name" 投递至 exp_mbx。
        // 参考写法:
        // exp_txn.result_o = in_txn.a_i + in_txn.b_i;
    endfunction

    virtual task run();
        log.fatal(name, "dut_rm_base::run() called directly; please instantiate a concrete RM subclass!");
    endtask

endclass : dut_rm_base

// -----------------------------------------------------------------------------
// Template 1: 0-Cycle / Combinational Immediate Detection RM
// -----------------------------------------------------------------------------
class dut_rm_comb extends dut_rm_base;

    function new(string name = "dut_rm_comb");
        super.new(name);
    endfunction

    virtual task run();
        dut_txn in_txn;
        dut_txn exp_txn;
        forever begin
            in_mbx.get(in_txn);
            if (vif.is_reset_active()) continue;
            calc_expected(in_txn, exp_txn);
            produced_cnt++;
            exp_mbx.put(exp_txn);
            `DUT_LOG_DBG(log, name, $sformatf("[0-Cycle RM] Generated EXP %s", exp_txn.sprint()));
        end
    endtask

endclass : dut_rm_comb

// -----------------------------------------------------------------------------
// Template 2: N-Cycle Pipeline Delay RM (Supports Global Stall Freeze & Reset)
// -----------------------------------------------------------------------------
class dut_rm_pipe #(int LATENCY = 1) extends dut_rm_base;

    typedef struct {
        bit     valid;
        dut_txn txn;
    } pipe_stage_t;

    pipe_stage_t stages[];
    int unsigned eff_latency;

    function new(string name = "dut_rm_pipe", int latency_override = LATENCY);
        super.new(name);
        eff_latency = (latency_override < 0) ? 0 : latency_override;
        if (eff_latency > 0) begin
            stages = new[eff_latency];
        end
        clear_pipeline();
    endfunction

    virtual function void clear_pipeline();
        foreach (stages[i]) begin
            stages[i].valid = 1'b0;
            stages[i].txn   = null;
        end
    endfunction

    virtual function void on_reset();
        super.on_reset();
        clear_pipeline();
        log.info(name, $sformatf("Cleared %0d-stage RM delay pipeline on reset.", eff_latency));
    endfunction

    virtual function bit is_pipeline_stalled();
        return dut_protocol::is_pipeline_stalled(vif);
    endfunction

    virtual task run();
        dut_txn in_txn;
        dut_txn exp_txn;
        forever begin
            // Synchronize cleanly in 0ps right after dut_monitor finishes sampling current mon_cb edge
            @(vif.mon_step_ev);
            if (vif.is_reset_active()) continue;

            // Freeze entire shift pipeline when downstream/global stall is active
            if (is_pipeline_stalled()) begin
                `DUT_LOG_DBG(log, name, "Pipeline frozen due to active stall/backpressure.");
                continue;
            end

            // Support 0-cycle combinational handshake mode (LATENCY=0)
            if (eff_latency == 0) begin
                if (in_mbx.try_get(in_txn)) begin
                    calc_expected(in_txn, exp_txn);
                    produced_cnt++;
                    exp_mbx.put(exp_txn);
                    `DUT_LOG_DBG(log, name, $sformatf("[0-Cycle Pipe RM] Emitted EXP %s", exp_txn.sprint()));
                end
                continue;
            end

            // 1. Emit oldest stage if valid
            if (stages[eff_latency - 1].valid) begin
                produced_cnt++;
                exp_mbx.put(stages[eff_latency - 1].txn);
                `DUT_LOG_DBG(log, name, $sformatf("[%0d-Cycle Pipe RM] Emitted EXP %s",
                                                  eff_latency, stages[eff_latency - 1].txn.sprint()));
            end

            // 2. Advance intermediate pipeline stages
            for (int i = eff_latency - 1; i > 0; i--) begin
                stages[i] = stages[i - 1];
            end

            // 3. Load stage[0] if a valid input handshake occurred on this cycle
            if (in_mbx.try_get(in_txn)) begin
                calc_expected(in_txn, exp_txn);
                stages[0].valid = 1'b1;
                stages[0].txn   = exp_txn;
            end else begin
                stages[0].valid = 1'b0;
                stages[0].txn   = null;
            end
        end
    endtask

endclass : dut_rm_pipe

// -----------------------------------------------------------------------------
// Template 3: Multi-Cycle Accumulation / Burst Packet RM (K-Beat Window)
// -----------------------------------------------------------------------------
class dut_rm_multicycle #(int WINDOW_LEN = 4) extends dut_rm_base;

    dut_txn      acc_buf[$];
    int unsigned target_beats;

    function new(string name = "dut_rm_multicycle", int beats = WINDOW_LEN);
        super.new(name);
        target_beats = (beats < 1) ? 1 : beats;
    endfunction

    virtual function void on_reset();
        super.on_reset();
        acc_buf.delete();
        log.info(name, "Cleared multi-cycle accumulation buffer on reset.");
    endfunction

    // Optional early trigger (e.g. packet tlast / eop signal)
    virtual function bit is_window_complete(dut_txn latest_txn);
        // TODO [可选]: 若协议由帧尾信号 (如 latest_txn.<last_i> == 1'b1) 触发输出，可在此添加或条件
        return (acc_buf.size() >= target_beats);
    endfunction

    // Aggregate K consecutive input beats into 1 expected output transaction
    virtual function void calc_multicycle(const ref dut_txn win[$], output dut_txn exp_txn);
        // Preserve latest beat's txn_id and input snapshot by default
        exp_txn = init_exp_from_in(win[win.size() - 1]);
        // TODO [可选]: 若使用 dut_rm_multicycle，请在此实现多拍累加、拼包或滑窗滤波的期望结果计算
        // 参考写法 (4拍累加示例):
        // exp_txn.sum_o = '0;
        // foreach (win[i]) exp_txn.sum_o += win[i].data_i;
    endfunction

    virtual task run();
        dut_txn in_txn;
        dut_txn exp_txn;
        forever begin
            in_mbx.get(in_txn);
            if (vif.is_reset_active()) continue;

            acc_buf.push_back(in_txn);
            if (is_window_complete(in_txn)) begin
                calc_multicycle(acc_buf, exp_txn);
                produced_cnt++;
                exp_mbx.put(exp_txn);
                `DUT_LOG_DBG(log, name, $sformatf("[Multi-Cycle RM] Aggregated %0d beats -> EXP %s",
                                                  acc_buf.size(), exp_txn.sprint()));
                // Clear buffer for batch/packet mode (or pop_front() for sliding-window mode)
                acc_buf.delete();
            end
        end
    endtask

endclass : dut_rm_multicycle

`endif // @@TOP_MODULE_UPPER@@_DUT_RM_SV
