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

@@IF S13_SUPPORTED@@
    bit scenario_active = 0;
@@ENDIF@@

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
@@IF F08_SUPPORTED@@        if (!scb.f08_mode())
@@ENDIF@@        mon.add_rm_in_mbx(rm_in_mbx);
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
@@IF F09_ENABLED@@        f09_declared_rm required_model;
        if(rm_q.size()!=1||!$cast(required_model,rm_q[0])||$test$plusargs("SVUT_OFFLINE_GOLDEN")||
           $test$plusargs("SVUT_OFFLINE_SCRIPT")||$test$plusargs("BYPASS_SCB"))begin
            $display("[SVUT_DPI_TOOL_ERROR] CODE=MODEL_BINDING");
            $fatal(1,"F09 requires the reviewed independent model and no bypass/offline overlap");
        end
@@ENDIF@@        mon.connect_obligations(scb);
@@IF F08_SUPPORTED@@        if (scb.f08_mode()) begin scb.f08_require_mode(); return; end
@@ENDIF@@        // 零修改兜底：TC 未挂载任何 RM 时补默认 comb RM，保证开箱即用
        if (rm_q.size() == 0) begin
            dut_rm_comb def_rm = new("rm_comb_default");
            bind_rm(def_rm);
            log.warn(name, "No Reference Model mounted; falling back to default dut_rm_comb.");
        end
    endfunction

    // Unified Asynchronous Reset Broadcast across All Environment Components
    virtual task on_reset();
        log.warn(name, "Asynchronous reset detected! Broadcasting on_reset() to all components...");
@@IF S13_SUPPORTED@@
        if (!scenario_active) vif.drive_reset_values();
@@ENDIF@@
@@IFNOT S13_SUPPORTED@@
        vif.drive_reset_values();
@@ENDIF@@
        drv.on_reset();
        mon.on_reset();
@@IF F08_SUPPORTED@@        if (!scb.f08_mode())
@@ENDIF@@        foreach (rm_q[i]) rm_q[i].on_reset();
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
@@IFNOT P12@@@@IF S13_SUPPORTED@@
                        begin if (!scenario_active) drv.run(); end
@@ENDIF@@
@@IFNOT S13_SUPPORTED@@
                        drv.run();
@@ENDIF@@
@@ENDIF@@                        mon.run();
                        begin : rm_threads
@@IF F08_SUPPORTED@@                            if (!scb.f08_mode()) begin
@@ENDIF@@                            foreach (rm_q[i]) begin
                                automatic int j = i;
                                fork rm_q[j].run(); join_none
                            end
                            wait fork;
@@IF F08_SUPPORTED@@                            end
@@ENDIF@@                        end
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
@@IF F09_ENABLED@@        foreach(rm_q[i])rm_q[i].close_model();
@@ENDIF@@    endtask

    virtual function bit drained();
        if (mon.has_pending_out_windows() || !scb.is_idle()) return 0;
@@IF F08_SUPPORTED@@        if (!scb.f08_mode())
@@ENDIF@@        foreach (rm_q[i]) if (rm_q[i].busy()) return 0;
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
@@IF ELASTIC@@        // A duplicated or silently lost physical handshake may still
        // produce correct payloads and matching RM predictions. Require the
        // actual monitor ACCEPT denominator to agree with the ordinary
        // generator driver's independent successful-return count.
@@IF S13_SUPPORTED@@        if (!scenario_active) begin
@@ENDIF@@        if (!mon.p08_check_driver_count(drv.p08_accepted_cnt)) begin
            log.error(name,$sformatf("P08 driver/monitor accepted count mismatch: driver=%0d actual=%0d",
                                    drv.p08_accepted_cnt,mon.p08_accepted));
        end
@@IF S13_SUPPORTED@@        end
@@ENDIF@@@@ENDIF@@        observer_pass = mon.observer_ok();
        if (!observer_pass)
            log.error(name, $sformatf("Physical output valid check failed: errors=%0d, pending=%0b",
                                     mon.valid_errors, mon.has_pending_out_windows()));
        if (!scb.bypass_check && !drained())
            log.error(name, "Pending monitor or scoreboard transactions at shutdown");
        scb_ok = scb.check_and_report();
@@IF P09_ENABLED@@        vif.p09_report();
        if(!vif.p09_report_ok()) begin
            scb_ok=0;log.error(name,"P09 control/data plan failed or incomplete");
        end
@@ENDIF@@        cov.report();
        log.report_summary();
        return (observer_pass && scb_ok && (log.error_cnt == 0) && (sva_errs == 0));
    endfunction

endclass : dut_env

`endif // @@TOP_MODULE_UPPER@@_DUT_ENV_SV
