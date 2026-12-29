// [文件功能]: 所有测试用例的面向对象虚基类 (base_test)，标准定义 build()、connect()、
//            run_stim()、wait_drain() 与 report() 生命周期阶段，并接收 +TXN_NUM 参数注入。
// [经典用法]: 具体测试用例（如 tc_sanity）继承本类，在 build() 中按需定制
//            RM 类型，在 run_stim() 中组合调用激励库或插入中途异步复位测试，
//            或重写 customize_txn() 按用例定制每笔 txn 的控制信号。
// [使用指南]: 新增测试用例请继承 base_test 并使用 `DUT_REGISTER_TEST(tc_name) 宏完成自注册。
`ifndef @@TOP_MODULE_UPPER@@_BASE_TEST_SV
`define @@TOP_MODULE_UPPER@@_BASE_TEST_SV

class base_test;
    string       name;
    dut_vif_t    vif;
    dut_logger   log;
    dut_env      env;

    int unsigned txn_num      = 100;  // Automatically injected by dut_test_mgr (+TXN_NUM=<int>)
    int unsigned drain_cycles = 1024; // Max post-stimulus pipeline drain cycles (Watchdog guards deadlock)

    function new(string name = "base_test");
        this.name = name;
        this.log  = new(name, LOG_INFO);
    endfunction

    virtual function string get_type_name();
        return "base_test";
    endfunction

    virtual function void configure(dut_vif_t vif, int unsigned txn_num);
        this.vif     = vif;
        this.txn_num = txn_num;
    endfunction

    virtual function void build();
        env = new("env", vif, log);
        env.build();
    endfunction

    virtual function void connect();
        env.connect();
    endfunction

    // Per-TC transaction customization hook: every stimulus applies this to each txn
    // right after create_txn() (i.e. after randomization and directed/boundary/toggle
    // body overrides). Default applies the centralized protocol control defaults.
    // Override in the derived testcase to customize control signals differently per TC:
    //   virtual function void customize_txn(dut_txn txn);
    //       dut_protocol::apply_ctrl_defaults(txn); // keep base normalization first
    //       txn.valid_i = 1'b1;                     // then add TC-specific overrides
    //   endfunction
    virtual function void customize_txn(dut_txn txn);
        dut_protocol::apply_ctrl_defaults(txn);
    endfunction

    // Helper method to bind and run any dut_stim_base subclass with configured txn_num
    virtual task start_stim(dut_stim_base stim, int unsigned custom_num = 0);
        int unsigned eff_num = (custom_num > 0) ? custom_num : this.txn_num;
@@IF P12@@        $fatal(1,"S12 reviewed burst is exclusive; random/directed generic stimulus unavailable");
@@ENDIF@@        stim.bind_channels(vif, env.drv, env.drv_req_mbx, log, eff_num);
        stim.parent_tc = this;
        stim.start();
    endtask

    // Override in derived testcases to launch specific stimulus sequences
    virtual task run_stim();
        random_stim stim = new("default_random_stim");
        start_stim(stim);
    endtask

    // Wait for DUT pipeline (including kind output windows) and Scoreboard queues to drain cleanly
    virtual task wait_drain();
        int unsigned idle_streak = 0;
        int unsigned max_drain   = drain_cycles;
        void'($value$plusargs("DRAIN_CYCLES=%d", max_drain));
        for (int unsigned cyc = 0; cyc < max_drain; cyc++) begin
            @(@@CLK_OPPOSITE_EDGE@@ vif.@@CLK_NAME@@);
            if (env.drained()) begin
                idle_streak++;
                if (idle_streak >= 8) break;
            end else begin
                idle_streak = 0;
            end
        end
        // Extra safety cycles for trailing assertions
        if (idle_streak < 8) log.error(name, "DRAIN TIMEOUT");
        repeat (4) @(@@CLK_OPPOSITE_EDGE@@ vif.@@CLK_NAME@@);
    endtask

    // Execute complete test lifecycle and return 1'b1 on PASS, 1'b0 on FAIL
    virtual task execute(output bit test_pass);
        log.info(name, $sformatf("========== Starting Testcase '%s' (txn_num=%0d) ==========",
                                 name, txn_num));
        build();
        connect();
@@IF S13_SUPPORTED@@
        env.scenario_active = $test$plusargs("SVUT_SCENARIO_MEMH");
        if ($test$plusargs("SVUT_SCENARIO_") && !env.scenario_active)
            $fatal(1,"[S13] Partial scenario runtime arguments");
@@ENDIF@@
@@IFNOT S13_SUPPORTED@@
        if ($test$plusargs("SVUT_SCENARIO_"))
            $fatal(1,"[S13] This generated TB does not support reviewed scenario replay");
@@ENDIF@@

        fork
            env.run();
        join_none

        // Wait for initial power-on async reset to release before driving stimulus
        vif.wait_reset_release();
@@IF S13_SUPPORTED@@
        if (env.scenario_active) vif.s13_run_plusargs();
        else run_stim();
@@ENDIF@@
@@IFNOT S13_SUPPORTED@@
        run_stim();
@@ENDIF@@
@@IF S05_SUPPORTED@@        // Timeout/invalid event plan is an explicit bounded stop. Do
        // not keep clocking a held request and accidentally accept work
        // beyond the recorded failed prefix.
        if (!vif.s05_failed) wait_drain();
@@ENDIF@@@@IFNOT S05_SUPPORTED@@        wait_drain();
@@ENDIF@@        env.stop_and_wait();
        test_pass = env.check_and_report();
@@IF S05_SUPPORTED@@        if (vif.s05_failed) test_pass=0;
@@ENDIF@@
        log.info(name, $sformatf("========== Finished Testcase '%s' (Result=%s) ==========",
@@IF F08_SUPPORTED@@                                 name, test_pass ? (dut_scb::f08_mode() ? "PENDING_EXTERNAL_GOLDEN" : "PASS") : "FAIL"));
@@ENDIF@@@@IFNOT F08_SUPPORTED@@                                 name, test_pass ? "PASS" : "FAIL"));
@@ENDIF@@
    endtask

endclass : base_test

`endif // @@TOP_MODULE_UPPER@@_BASE_TEST_SV
