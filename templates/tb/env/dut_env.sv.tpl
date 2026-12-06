// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的顶层验证环境容器 (dut_env)，聚合 Driver、Monitor、
//            多态参考模型句柄 (dut_rm_base)、Scoreboard 与 Coverage，并实现全环境异步复位广播。
// [经典用法]: 由 base_test 例化管理；支持子类 TC 在 build() 阶段调用 set_rm() 注入不同 RM 子类；
//            运行期实时监听异步复位，一旦触发立即安全挂起驱动、拉回安全复位态、清空各组件缓存并在释放后无缝恢复。
// [使用指南]: 架构级容器组件，一般无需直接修改；如需挂载额外 Agent/Sub-Env 可继承扩展。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_ENV_SV
`define @@TOP_MODULE_UPPER@@_DUT_ENV_SV

class dut_env;
    string               name;
    dut_vif_t            vif;
    dut_logger           log;

    // Inter-Component Communication Mailboxes
    mailbox #(dut_txn)   drv_req_mbx;
    mailbox #(dut_txn)   mon2rm_mbx;
    mailbox #(dut_txn)   mon2scb_mbx;
    mailbox #(dut_txn)   mon2cov_in_mbx;
    mailbox #(dut_txn)   mon2cov_out_mbx;
    mailbox #(dut_txn)   rm2scb_mbx;

    // Verification Sub-Components (rm uses polymorphic base handle)
    dut_driver           drv;
    dut_monitor          mon;
    dut_rm_base          rm;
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
        // Bounded depth-1 request mailbox enforces closed-loop backpressure with Stimulus
        drv_req_mbx     = new(1);
        mon2rm_mbx      = new();
        mon2scb_mbx     = new();
        mon2cov_in_mbx  = new();
        mon2cov_out_mbx = new();
        rm2scb_mbx      = new();

        drv = new("drv", vif, drv_req_mbx, log);
        mon = new("mon", vif, mon2rm_mbx, mon2scb_mbx, mon2cov_in_mbx, mon2cov_out_mbx, log);
        // Default RM is 0-cycle combinational; testcases can replace via set_rm()
        rm  = new_default_rm();
        scb = new("scb", rm2scb_mbx, mon2scb_mbx, log);
        cov = new("cov", mon2cov_in_mbx, mon2cov_out_mbx, log);
    endfunction

    virtual function dut_rm_base new_default_rm();
        dut_rm_comb def_rm = new("rm_comb_default");
        return def_rm;
    endfunction

    // Allow testcases to inject a specific RM subclass (0-cycle, N-cycle pipe, multi-cycle)
    virtual function void set_rm(dut_rm_base custom_rm);
        if (custom_rm == null) begin
            log.fatal(name, "Attempted to inject null Reference Model into dut_env!");
        end
        this.rm = custom_rm;
        this.rm.bind_channels(vif, mon2rm_mbx, rm2scb_mbx, log);
        log.info(name, $sformatf("Switched active Reference Model to '%s'", custom_rm.name));
    endfunction

    virtual function void connect();
        rm.bind_channels(vif, mon2rm_mbx, rm2scb_mbx, log);
    endfunction

    // Unified Asynchronous Reset Broadcast across All Environment Components
    virtual task on_reset();
        log.warn(name, "Asynchronous reset detected! Broadcasting on_reset() to all components...");
        vif.drive_reset_values();
        drv.on_reset();
        mon.on_reset();
        rm.on_reset();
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
                        rm.run();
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

    virtual function bit check_and_report();
        bit          scb_ok;
        int unsigned sva_errs;
        sva_errs = g_sva_err_cnt - sva_err_base;
        if (sva_errs > 0) begin
            log.error(name, $sformatf("Detected %0d SVA assertion failure(s) during testcase execution!", sva_errs));
        end
        scb_ok = scb.check_and_report();
        cov.report();
        log.report_summary();
        return (scb_ok && (log.error_cnt == 0) && (sva_errs == 0));
    endfunction

endclass : dut_env

`endif // @@TOP_MODULE_UPPER@@_DUT_ENV_SV
