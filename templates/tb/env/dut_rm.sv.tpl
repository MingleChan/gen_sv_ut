// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的参考模型库 (dut_rm)：抽象基类 dut_rm_base 及 3 种检测模板：
//              1) dut_rm_comb       : 当拍检测（0-cycle 组合逻辑）
//              2) dut_rm_pipe       : N-cycle 固定延时流水线（0ps 事件同步、可复位冻结）
//              3) dut_rm_multicycle : K 拍拼包/累加/滑窗（per-kind 并行窗口，按时间位置归属数据拍）
// [经典用法]: TC 在 build() 中通过 env.add_rm(rm, kinds) 挂载（kinds 空名单=全消费），继承模板类
//            重写 calc_expected() / calc_multicycle() 填入黄金算法（或调用 DPI-C）。
// [使用指南]: 按 @@TOP_MODULE@@ 的延时特性选择模板类，在下方 TODO 标记处实现期望值计算。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_RM_SV
`define @@TOP_MODULE_UPPER@@_DUT_RM_SV

// Abstract Reference Model Base Class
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

    virtual function void on_reset();
        dut_txn dummy;
        while (in_mbx != null && in_mbx.try_get(dummy)) begin end
        log.info(name, "Reference Model base input queue flushed on reset.");
    endfunction

    // Kind 认领名单：由 dut_env::add_rm(rm, kinds) 声明式赋值；空 = 未声明 = 消费全部 kind（单 RM）
    string               owned_kinds[$];

    // 唯一消费过滤钩子（可重写定制）：名单空 = 全消费；kind 为 ""（无 vld 判命中的拍）
    // 默认消费；名单非空 = 仅消费名单内 kind
    virtual function bit accepts(string kind);
        if (owned_kinds.size() == 0) return 1'b1;
        if (kind == "") return 1'b1;
        foreach (owned_kinds[i]) begin
            if (owned_kinds[i] == kind) return 1'b1;
        end
        return 1'b0;
    endfunction

    // 克隆输入事务为期望事务底板（保留激励快照与 txn_id）
    virtual function dut_txn init_exp_from_in(dut_txn in_txn);
        dut_txn exp_txn = in_txn.clone();
@@RM_DEFAULT_CALC_BODY@@
        return exp_txn;
    endfunction

    // 单笔黄金计算（子类重写或在此填入算法）
    virtual function void calc_expected(dut_txn in_txn, ref dut_txn exp_txn);
        exp_txn = init_exp_from_in(in_txn);
        // TODO [必改]: 填入 @@TOP_MODULE@@ 单笔黄金算法（comb/pipe RM 使用），并对需比对的输出置位 exp_txn.check_<port> = 1'b1（默认全为 0）
        // 提示: 1) check_<port> 默认为 1'b0（不比对），请对需校验的输出显式置位 exp_txn.check_<port> = 1'b1;
        //       2) 多输出不同延迟场景下，可克隆多份 exp_txn 分别设置 exp_txn.channel = "ch_name" 投递至 exp_mbx。
        // 参考写法:
        // exp_txn.result_o       = in_txn.a_i + in_txn.b_i;
        // exp_txn.check_result_o = 1'b1;
    endfunction

    virtual task run();
        log.fatal(name, "dut_rm_base::run() called directly; please instantiate a concrete RM subclass!");
    endtask

endclass : dut_rm_base

// Template 1: 0-Cycle / Combinational Immediate Detection RM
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
            if (!in_txn.beat_valid) continue; // 非 valid 拍仅由多拍拼包 RM 消费
            if (!accepts(dut_protocol::get_beat_kind(in_txn))) continue;
            calc_expected(in_txn, exp_txn);
            produced_cnt++;
            exp_mbx.put(exp_txn);
            `DUT_LOG_DBG(log, name, $sformatf("[0-Cycle RM] Generated EXP %s", exp_txn.sprint()));
        end
    endtask

endclass : dut_rm_comb

// Template 2: N-Cycle Pipeline Delay RM (supports single or multiple out_lat output beats per input)
class dut_rm_pipe #(int LATENCY = 1) extends dut_rm_base;

    typedef struct {
        int unsigned lat_left;
        dut_txn      txn;
    } pipe_entry_t;

    pipe_entry_t pending_q[$];
    int unsigned eff_latency;

    function new(string name = "dut_rm_pipe", int latency_override = LATENCY);
        super.new(name);
        eff_latency = (latency_override < 0) ? 0 : latency_override;
        clear_pipeline();
    endfunction

    virtual function void clear_pipeline();
        pending_q.delete();
    endfunction

    virtual function void on_reset();
        super.on_reset();
        clear_pipeline();
        log.info(name, $sformatf("Cleared %0d-stage RM delay pipeline on reset.", eff_latency));
    endfunction

    // 单拍多输出计算钩子：默认转调单拍 calc_expected（1进1出子类只需重写 calc_expected）；
    // 1进多出（指令表 out_lat 含多个延迟）子类可重写本函数，按 out_beat_idx = 0..B-1 分别计算各输出拍期望
    virtual function void calc_pipe_expected(dut_txn in_txn, int unsigned out_beat_idx, ref dut_txn exp_txn);
        calc_expected(in_txn, exp_txn);
    endfunction

    virtual task run();
        dut_txn      in_txn;
        dut_txn      exp_txn;
        string       beat_kind;
        int unsigned lat_list[$];
        pipe_entry_t entry;
        forever begin
            // 与 monitor 当前 mon_cb 边沿的采样完成点做 0ps 干净同步
            @(vif.mon_step_ev);
            if (vif.is_reset_active()) continue;

            // 1. 仅在本 RM 认领的 valid 拍按指令表 out_lat 列表入队（兼容单输出与多输出不同延迟）
            if (in_mbx.try_get(in_txn) && in_txn.beat_valid) begin
                beat_kind = dut_protocol::get_beat_kind(in_txn);
                if (accepts(beat_kind)) begin
                    lat_list = dut_protocol::get_instr_cfg(beat_kind).out_lat;
                    if (lat_list.size() == 0) begin
                        lat_list = '{eff_latency};
                    end else if (lat_list.size() == 1 && lat_list[0] == 0 && eff_latency > 0) begin
                        lat_list[0] = eff_latency;
                    end
                    foreach (lat_list[b]) begin
                        calc_pipe_expected(in_txn, b, exp_txn);
                        if (beat_kind != "") exp_txn.channel = beat_kind;
                        entry.lat_left = lat_list[b];
                        entry.txn      = exp_txn;
                        pending_q.push_back(entry);
                    end
                end
            end

            // 2. 发射本拍倒计数归零的期望事务，并对其余在途项倒计数（与 monitor 输出窗口逐拍镜像对齐）
            for (int i = 0; i < pending_q.size(); i++) begin
                if (pending_q[i].lat_left == 0) begin
                    produced_cnt++;
                    exp_mbx.put(pending_q[i].txn);
                    `DUT_LOG_DBG(log, name, $sformatf("[Pipe RM] Emitted EXP %s", pending_q[i].txn.sprint()));
                    pending_q.delete(i);
                    i--;
                end
            end
            for (int i = 0; i < pending_q.size(); i++) begin
                if (pending_q[i].lat_left > 0) begin
                    pending_q[i].lat_left--;
                end
            end
        end
    endtask

endclass : dut_rm_pipe

// Template 3: Multi-Cycle Accumulation / Burst Packet RM (Per-Kind Parallel Windows + Out-Latency Countdown)
class dut_rm_multicycle #(int WINDOW_LEN = 4) extends dut_rm_base;

    typedef struct {
        int unsigned lat_left;
        dut_txn      txn;
    } mc_out_entry_t;

    dut_txn        win_q[string][$]; // Per-kind 并行拼包窗口（整拍快照）
    mc_out_entry_t pending_q[$];     // 按 out_lat 剩余延迟逐拍倒计时的发射队列（与 monitor 输出窗口镜像对齐）
    int unsigned   target_beats;
    string         kinds[$];

    function new(string name = "dut_rm_multicycle", int beats = WINDOW_LEN);
        super.new(name);
        target_beats = (beats < 1) ? 1 : beats;
        dut_protocol::get_instruction_kinds(kinds);
    endfunction

    virtual function void on_reset();
        super.on_reset();
        win_q.delete();
        pending_q.delete();
        log.info(name, "Cleared all per-kind multi-cycle windows and pending outputs on reset.");
    endfunction

    // 窗口凑满判定（表内 in_beats 优先，0 时回落构造拍数——单指令兼容路径）
    virtual function bit is_window_complete(string kind, dut_txn latest_txn);
        int unsigned beats = dut_protocol::get_instr_cfg(kind).in_beats;
        if (beats == 0) beats = target_beats;
        return (win_q[kind].size() >= beats);
    endfunction

    // Per-kind 期望计算：各指令从整拍快照 win[] 中取自己的端口字段（数据拍无 kind 标签，
    // 归属纯由该 kind vld 包首后的时间位置决定）；out_beat_idx 区分同一指令的多个输出拍
    virtual function void calc_multicycle(string kind, const ref dut_txn win[$],
                                          int unsigned out_beat_idx, output dut_txn exp_txn);
        exp_txn = init_exp_from_in(win[0]);
        // TODO [必改-多拍]: 使用 dut_rm_multicycle 时按 kind 实现多拍期望算法，并对需比对的输出置位 exp_txn.check_<port> = 1'b1
        // 参考写法 (kind 分支 + 多拍累加示例):
        // case (kind)
        //     "A": begin foreach (win[i]) exp_txn.sum_o += win[i].a_data_i; exp_txn.check_sum_o = 1'b1; end
        //     "B": begin foreach (win[i]) exp_txn.sum_o += win[i].b_data_i; exp_txn.check_sum_o = 1'b1; end
        // endcase
    endfunction

    virtual task run();
        dut_txn        in_txn;
        dut_txn        exp_txn;
        int unsigned   lat_list[$];
        int unsigned   elapsed;
        mc_out_entry_t entry;
        forever begin
            // 与 monitor 当前 mon_cb 边沿的采样完成点做 0ps 干净同步（与 dut_rm_pipe 一致）
            @(vif.mon_step_ev);
            if (vif.is_reset_active()) continue;

            // 1. 消费本拍输入并推进各 kind 拼包窗口；窗口凑满时按剩余 out_lat 压入 pending_q
            if (in_mbx.try_get(in_txn)) begin
                foreach (kinds[k]) begin : per_kind
                    // 未认领的 kind 整体跳过（不开窗、不累加、不判满）
                    if (!accepts(kinds[k])) continue;

                    // kind 包首拍或窗口在途即入窗（时间位置归属；支持窗口内含多个重叠包首）
                    if (dut_protocol::is_kind_head(kinds[k], in_txn) || (win_q[kinds[k]].size() > 0)) begin
                        win_q[kinds[k]].push_back(in_txn);
                    end

                    if (win_q[kinds[k]].size() > 0 && is_window_complete(kinds[k], in_txn)) begin
                        // 按指令表 out_lat 列表逐输出拍计算期望，扣除窗口凑满已消耗拍数 (size-1) 后入队倒计时
                        // 确保多包首重叠/背靠背交错或非升序 out_lat 时，EXP 与 monitor ACT 严格按到期拍对齐
                        lat_list = dut_protocol::get_instr_cfg(kinds[k]).out_lat;
                        if (lat_list.size() == 0) lat_list = '{0};
                        elapsed = win_q[kinds[k]].size() - 1;
                        for (int unsigned b = 0; b < lat_list.size(); b++) begin : emit_out_beats
                            calc_multicycle(kinds[k], win_q[kinds[k]], b, exp_txn);
                            exp_txn.channel = kinds[k];
                            entry.lat_left  = (lat_list[b] > elapsed) ? (lat_list[b] - elapsed) : 0;
                            entry.txn       = exp_txn;
                            pending_q.push_back(entry);
                            `DUT_LOG_DBG(log, name, $sformatf("[Multi-Cycle RM] Kind '%s' aggregated %0d beats, out beat %0d/%0d (rem_lat=%0d) -> queued EXP %s",
                                                              kinds[k], win_q[kinds[k]].size(), b + 1, lat_list.size(), entry.lat_left, exp_txn.sprint()));
                        end
                        // 滑窗弹出：先弹出已消费的窗首，再持续弹出直到下一个 head 停在窗首
                        // （该 head 锚定下一窗口；两 head 之间的拍属于刚完成的窗口，随之丢弃）
                        win_q[kinds[k]].pop_front();
                        while (win_q[kinds[k]].size() > 0
                               && !dut_protocol::is_kind_head(kinds[k], win_q[kinds[k]][0])) begin
                            win_q[kinds[k]].pop_front();
                        end
                    end
                end
            end

            // 2. 发射本拍倒计数归零的期望事务，并对其余在途项倒计数（与 monitor 输出窗口逐拍镜像对齐）
            for (int i = 0; i < pending_q.size(); i++) begin
                if (pending_q[i].lat_left == 0) begin
                    produced_cnt++;
                    exp_mbx.put(pending_q[i].txn);
                    `DUT_LOG_DBG(log, name, $sformatf("[Multi-Cycle RM] Emitted EXP [ch=%s] %s",
                                                      pending_q[i].txn.channel, pending_q[i].txn.sprint()));
                    pending_q.delete(i);
                    i--;
                end
            end
            for (int i = 0; i < pending_q.size(); i++) begin
                if (pending_q[i].lat_left > 0) begin
                    pending_q[i].lat_left--;
                end
            end
        end
    endtask

endclass : dut_rm_multicycle

`endif // @@TOP_MODULE_UPPER@@_DUT_RM_SV
