// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的自动比对计分板 (dut_scb)，接收 RM 期望事务与 Monitor
//            实际输出事务进行逐笔比对；比对失败时精准输出出错 txn_id、触发该结果的输入激励快照
//            以及期望值与实际值的逐字段十六进制差异对比表。
// [经典用法]: 由 dut_env 自动例化连接；支持中途异步复位自动清空待比对队列，并在仿真结束时
//            检查是否存在残留未匹配的孤儿事务 (orphan transactions)。
// [使用指南]: 已根据 DUT 输出端口自动生成逐字段十六进制比对报告；若需乱序比对可将队列改为关联数组。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_SCB_SV
`define @@TOP_MODULE_UPPER@@_DUT_SCB_SV

class dut_scb;
    string               name;
    dut_logger           log;
    mailbox #(dut_txn)   exp_mbx;
    mailbox #(dut_txn)   act_mbx;

    dut_txn              exp_q[$];
    dut_txn              act_q[$];

    int unsigned         match_cnt          = 0;
    int unsigned         mismatch_cnt       = 0;
    int unsigned         checked_fields_cnt = 0;
    int unsigned         bypassed_cnt       = 0;
    int unsigned         reset_cnt          = 0;
    bit                  bypass_check       = 1'b0;

    function new(
        string             name    = "dut_scb",
        mailbox #(dut_txn) exp_mbx = null,
        mailbox #(dut_txn) act_mbx = null,
        dut_logger         log     = null
    );
        this.name    = name;
        this.exp_mbx = exp_mbx;
        this.act_mbx = act_mbx;
        this.log     = log;
        if ($test$plusargs("BYPASS_SCB")) begin
            this.bypass_check = 1'b1;
            if (this.log != null) begin
                this.log.warn(name, "+BYPASS_SCB active: Scoreboard comparison bypassed (bring-up / waveform mode).");
            end
        end
    endfunction

    // Reset cleanup invoked by dut_env::on_reset()
    virtual function void on_reset();
        dut_txn dummy;
        reset_cnt++;
        exp_q.delete();
        act_q.delete();
        while (exp_mbx != null && exp_mbx.try_get(dummy)) begin end
        while (act_mbx != null && act_mbx.try_get(dummy)) begin end
        log.info(name, $sformatf("Scoreboard queues flushed on async reset (reset_cnt=%0d).", reset_cnt));
    endfunction

    virtual function bit is_idle();
        return (exp_q.size() == 0 && act_q.size() == 0 &&
                exp_mbx.num() == 0 && act_mbx.num() == 0);
    endfunction

    virtual task run();
        fork
            collect_exp_loop();
            collect_act_loop();
        join
    endtask

    virtual task collect_exp_loop();
        dut_txn exp_txn;
        forever begin
            exp_mbx.get(exp_txn);
            exp_q.push_back(exp_txn);
            compare_available();
        end
    endtask

    virtual task collect_act_loop();
        dut_txn act_txn;
        forever begin
            act_mbx.get(act_txn);
            act_q.push_back(act_txn);
            compare_available();
        end
    endtask

    virtual function void compare_available();
        dut_txn      exp_txn;
        dut_txn      act_txn;
        int unsigned field_cnt;
        bit          ok;
        if (bypass_check) begin
            while (exp_q.size() > 0) void'(exp_q.pop_front());
            while (act_q.size() > 0) begin
                act_txn = act_q.pop_front();
                bypassed_cnt++;
                log.debug(name, $sformatf("BYPASS [act_seq=%0d] %s",
                                          act_txn.txn_id, act_txn.sprint_outputs()));
            end
            return;
        end
        while (exp_q.size() > 0 && act_q.size() > 0) begin
            exp_txn = exp_q.pop_front();
            act_txn = act_q.pop_front();

            ok = exp_txn.compare_fields(act_txn, field_cnt);
            checked_fields_cnt += field_cnt;
            if (field_cnt == 0) begin
                mismatch_cnt++;
                log.error(name, $sformatf(
                    "RM txn_id=%0d has 0 enabled check_<port> fields! Enable check_<port>=1 or pass +BYPASS_SCB.",
                    exp_txn.txn_id
                ));
            end else if (ok) begin
                match_cnt++;
                log.debug(name, $sformatf("PASS [txn_id=%0d, fields=%0d] %s",
                                          exp_txn.txn_id, field_cnt, act_txn.sprint_outputs()));
            end else begin
                mismatch_cnt++;
                log.error(name, format_mismatch_report(exp_txn, act_txn));
            end
        end
    endfunction

    virtual function string format_mismatch_report(dut_txn exp, dut_txn act);
        string diff_s;
        diff_s = "\n========================================================================\n";
        diff_s = {diff_s, $sformatf("  [SCB MISMATCH] RM txn_id=%0d (@ %0t) vs DUT out_seq=%0d (@ %0t)\n",
                                    exp.txn_id, exp.timestamp, act.txn_id, act.timestamp)};
        diff_s = {diff_s, "------------------------------------------------------------------------\n"};
        diff_s = {diff_s, $sformatf("  Trigger Input Snapshot : { %s}\n", exp.sprint_inputs())};
        diff_s = {diff_s, "------------------------------------------------------------------------\n"};
        diff_s = {diff_s, "  Field-by-Field Hex Comparison (Expected RM vs Actual DUT):\n"};
@@SCB_DIFF_BODY@@
        diff_s = {diff_s, "========================================================================"};
        return diff_s;
    endfunction

    virtual function bit check_and_report();
        bit pass = 1'b1;
        if (bypass_check) begin
            $display("------------------------------------------------------------------------");
            $display("  [SCOREBOARD SUMMARY] BYPASS MODE (+BYPASS_SCB) | ACT OBSERVED: %0d | RESETS: %0d",
                     bypassed_cnt, reset_cnt);
            $display("------------------------------------------------------------------------");
            return 1'b1;
        end
        if (exp_q.size() != 0) begin
            log.error(name, $sformatf(
                "MISSING DUT outputs at end of test! %0d expected transaction(s) never arrived (first missing txn_id=%0d).",
                exp_q.size(), exp_q[0].txn_id
            ));
            pass = 1'b0;
        end
        if (act_q.size() != 0) begin
            log.error(name, $sformatf(
                "UNEXPECTED extra DUT outputs at end of test! %0d unexpected output(s) observed (first act_seq=%0d).",
                act_q.size(), act_q[0].txn_id
            ));
            pass = 1'b0;
        end
        if (match_cnt == 0 && mismatch_cnt == 0) begin
            log.warn(name, "0 transactions compared by Scoreboard! Please verify handshake expressions in dut_monitor/dut_driver.");
        end
        if (mismatch_cnt != 0) begin
            pass = 1'b0;
        end
        $display("------------------------------------------------------------------------");
        $display("  [SCOREBOARD SUMMARY] MATCH: %0d | MISMATCH: %0d | FIELDS: %0d | MISSING: %0d | UNEXPECTED: %0d | RESETS: %0d",
                 match_cnt, mismatch_cnt, checked_fields_cnt, exp_q.size(), act_q.size(), reset_cnt);
        $display("------------------------------------------------------------------------");
        return pass;
    endfunction

endclass : dut_scb

`endif // @@TOP_MODULE_UPPER@@_DUT_SCB_SV
