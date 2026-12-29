// [文件功能]: 模块 @@TOP_MODULE@@ 的冒烟基础用例 (tc_sanity)，演示使用单拍/组合
//            参考模型 (dut_rm_comb) 依次执行定向激励、边界值激励、翻转激励与随机激励。
// [经典用法]: 默认回归首跑用例（不传 +TC 时默认执行本用例），可通过 +TXN_NUM=<int> 动态控制规模。
// [使用指南]: 若 @@TOP_MODULE@@ 为带固定时钟周期延迟的时序模块，请将 build() 中的 dut_rm_comb
//            替换为 dut_rm_pipe #(.LATENCY(N)) 或您派生的自定义 RM 子类。
`ifndef @@TOP_MODULE_UPPER@@_TC_SANITY_SV
`define @@TOP_MODULE_UPPER@@_TC_SANITY_SV

class tc_sanity extends base_test;
    `DUT_REGISTER_TEST(tc_sanity)

    function new(string name = "tc_sanity");
        super.new(name);
    endfunction

    virtual function void build();
        dut_rm_comb c_rm;
        super.build();

        // TODO [可选]: 按需替换为 dut_rm_pipe / dut_rm_multicycle 或自定义 RM 子类，并通过 env.add_rm(rm, kinds) 声明认领的指令
@@IF P09_ENABLED@@        begin
            p09_declared_rm model=new("declared_csr_snapshot_model");
            c_rm=model;
        end
@@ENDIF@@@@IFNOT P09_ENABLED@@@@IF F09_ENABLED@@        begin
            f09_declared_rm model=new("declared_dpi_model");
            c_rm=model;
        end
@@ENDIF@@@@IFNOT F09_ENABLED@@        c_rm = new("sanity_rm_comb");
@@ENDIF@@@@ENDIF@@        env.add_rm(c_rm, '{}); // 空名单 = 未声明归属 = 消费全部 kind（单 RM 场景）
    endfunction

    virtual task run_stim();
@@IF P12@@        env.drv.run_burst_plan();
@@ENDIF@@@@IFNOT P12@@@@IF P09_ENABLED@@@@P09_PHASE_RUN@@
@@ENDIF@@@@IFNOT P09_ENABLED@@        int unsigned n_dir, n_bnd, n_tog, n_rnd;
        directed_stim dir_s = new("dir_stim");
        boundary_stim bnd_s = new("bnd_stim");
        toggle_stim   tog_s = new("tog_stim");
        random_stim   rnd_s = new("rnd_stim");

        // Safely split total +TXN_NUM across directed, boundary, toggle, and random phases (safe for TXN_NUM=1..3)
        n_dir = txn_num / 4;
        n_bnd = txn_num / 4;
        n_tog = txn_num / 4;
        n_rnd = txn_num - (n_dir + n_bnd + n_tog);

        if (n_dir > 0) start_stim(dir_s, n_dir);
        if (n_bnd > 0) start_stim(bnd_s, n_bnd);
        if (n_tog > 0) start_stim(tog_s, n_tog);
        if (n_rnd > 0) start_stim(rnd_s, n_rnd);
@@ENDIF@@@@ENDIF@@    endtask

endclass : tc_sanity

`endif // @@TOP_MODULE_UPPER@@_TC_SANITY_SV
