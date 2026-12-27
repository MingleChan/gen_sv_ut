// [文件功能]: 模块 @@TOP_MODULE@@ 的顶层验证环境容器 (dut_env)：聚合 Driver、Monitor、RM 队列、
//            Scoreboard 与 Coverage，运行期实时监听异步复位（触发即广播清空、释放后无缝恢复）。
// [经典用法]: 由 base_test 例化管理；TC 在 build() 中调用唯一挂载 API add_rm(rm, kinds)——
//            每个 RM 独立输入邮箱、共用 scb 通道化比对，输入扇出由 monitor 每拍内联完成。
// [使用指南]: 架构级容器组件，一般无需直接修改；如需挂载额外 Agent/Sub-Env 可继承扩展。
`ifndef @@TOP_MODULE_UPPER@@_DUT_ENV_SV
`define @@TOP_MODULE_UPPER@@_DUT_ENV_SV

class dut_env;
    string               name;
    dut_vif_t            vif;
    dut_logger           log;

    // Inter-Component Communication Mailboxes (per-RM input mailboxes are
    // created dynamically in bind_rm(); monitor fans out inline every beat)
    mailbox #(dut_txn)   drv_req_mbx;
    mailbox #(dut_txn)   mon2scb_mbx;
    mailbox #(dut_txn)   mon2cov_in_mbx;
    mailbox #(dut_txn)   mon2cov_out_mbx;
    mailbox #(dut_txn)   rm2scb_mbx;

    // Verification Sub-Components (rm_q holds all parallel Reference Models
    // sharing rm2scb_mbx channelized comparison)
    dut_driver           drv;
    dut_monitor          mon;
    dut_rm_base          rm_q[$];
    dut_scb              scb;
    dut_cov              cov;

    protected bit          is_running     = 1'b0;
    protected bit          stop_requested = 1'b0;
    protected int unsigned sva_err_base   = 0;
    protected event        stop_ev;

    function new(string name = "dut_env", dut_vif_t vif = null, dut_logger log = null);
        this.name = name;
        this.vif  = vif;
        this.log  = log;
    endfunction

    virtual function void build();
        sva_err_base    = g_sva_err_cnt;
        // Bounded depth-1 request mailbox keeps Stimulus in step with Driver
        drv_req_mbx     = new(1);
        mon2scb_mbx     = new();
        mon2cov_in_mbx  = new();
        mon2cov_out_mbx = new();
        rm2scb_mbx      = new();

        drv = new("drv", vif, drv_req_mbx, log);
        mon = new("mon", vif, mon2scb_mbx, mon2cov_in_mbx, mon2cov_out_mbx, log);
        scb = new("scb", rm2scb_mbx, mon2scb_mbx, log);
        cov = new("cov", mon2cov_in_mbx, mon2cov_out_mbx, log);
    endfunction

    // 挂载单个 RM：独立输入邮箱（注册到 monitor 供内联扇出）+ 共用 scb 邮箱
    protected function void bind_rm(dut_rm_base rm_obj);
        mailbox #(dut_txn) rm_in_mbx;
        rm_in_mbx = new();
        mon.add_rm_in_mbx(rm_in_mbx);
        rm_obj.bind_channels(vif, rm_in_mbx, rm2scb_mbx, log);
        rm_q.push_back(rm_obj);
    endfunction

    // 唯一 RM 挂载 API（TC 的 build() 中调用）：
    //   kinds 非空 = 该 RM 仅消费名单内 kind；为空 = 消费全部 kind（单 RM 场景）
    //   示例: env.add_rm(a_rm, '{"A"});  env.add_rm(b_rm, '{"B"});  env.add_rm(c_rm, '{});
    virtual function void add_rm(dut_rm_base custom_rm, string kinds[$]);
        string kinds_csv;
        if (custom_rm == null) begin
            log.fatal(name, "Attempted to mount null Reference Model into dut_env!");
        end
        bind_rm(custom_rm);
        if (kinds.size() > 0) begin
            custom_rm.owned_kinds = kinds;
        end
        foreach (kinds[i]) begin
            kinds_csv = (kinds_csv == "") ? kinds[i] : {kinds_csv, ",", kinds[i]};
        end
        log.info(name, $sformatf("Mounted Reference Model '%s' owning kind(s) [%s] (total RMs %0d)",
                                 custom_rm.name, (kinds.size() == 0) ? "<all>" : kinds_csv, rm_q.size()));
    endfunction

    virtual function void connect();
        mon.connect_obligations(scb);
        // 零修改兜底：TC 未挂载任何 RM 时补默认 comb RM，保证开箱即用
        if (rm_q.size() == 0) begin
            dut_rm_comb def_rm = new("rm_comb_default");
            bind_rm(def_rm);
            log.warn(name, "No Reference Model mounted; falling back to default dut_rm_comb.");
        end
    endfunction

    // Unified Asynchronous Reset Broadcast across All Environment Components
    virtual task on_reset();
        log.warn(name, "Asynchronous reset detected! Broadcasting on_reset() to all components...");
        vif.drive_reset_values();
        drv.on_reset();
        mon.on_reset();
        foreach (rm_q[i]) rm_q[i].on_reset();
        scb.on_reset();
        cov.on_reset();
    endtask

    // Reset-Aware Supervisory Run Loop (Supports Power-On & Mid-Simulation Async Reset)
    virtual task run();
        is_running     = 1'b1;
        stop_requested = 1'b0;
        while (!stop_requested) begin
            if (vif.is_reset_active()) begin
                on_reset();
                vif.wait_reset_release();
                log.info(name, "Asynchronous reset released; starting/resuming active env threads.");
            end

            fork
                begin : active_env_threads
                    fork
                        drv.run();
                        mon.run();
                        begin : rm_threads
                            foreach (rm_q[i]) begin
                                automatic int j = i;
                                fork rm_q[j].run(); join_none
                            end
                            wait fork;
                        end
                        scb.run();
                        cov.run();
                    join
                end
                begin : async_reset_watcher
                    vif.wait_reset_assert();
                end
                begin : env_stop_watcher
                    @(stop_ev);
                end
            join_any
            disable fork;

            if (!stop_requested && vif.is_reset_active()) begin
                on_reset();
                vif.wait_reset_release();
                log.info(name, "Asynchronous reset recovery complete; seamlessly resuming env.");
            end
        end
        is_running = 1'b0;
    endtask

    virtual function void stop();
        stop_requested = 1'b1;
        -> stop_ev;
    endfunction

    // Stop env threads and wait until disable fork completes (essential for +TC=all isolation)
    virtual task stop_and_wait();
        stop();
        wait (!is_running);
    endtask

    virtual function bit drained();
        if (mon.has_pending_out_windows() || !scb.is_idle()) return 0;
        foreach (rm_q[i]) if (rm_q[i].busy()) return 0;
        return 1;
    endfunction

    virtual function bit check_and_report();
        bit          scb_ok;
        bit          observer_pass;
        int unsigned sva_errs;
        sva_errs = g_sva_err_cnt - sva_err_base;
        if (sva_errs > 0) begin
            log.error(name, $sformatf("Detected %0d SVA assertion failure(s) during testcase execution!", sva_errs));
        end
        // The independent pin check remains binding even with +BYPASS_SCB.
        observer_pass = mon.observer_ok();
        if (!observer_pass)
            log.error(name, $sformatf("Physical output valid check failed: errors=%0d, pending=%0b",
                                     mon.valid_errors, mon.has_pending_out_windows()));
        if (!scb.bypass_check && !drained())
            log.error(name, "Pending monitor or scoreboard transactions at shutdown");
        scb_ok = scb.check_and_report();
        cov.report();
        log.report_summary();
        return (observer_pass && scb_ok && (log.error_cnt == 0) && (sva_errs == 0));
    endfunction

endclass : dut_env

`endif // @@TOP_MODULE_UPPER@@_DUT_ENV_SV
