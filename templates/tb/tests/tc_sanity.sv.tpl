// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的冒烟基础用例 (tc_sanity)，演示无反压条件下使用单拍/组合
//            参考模型 (dut_rm_comb) 依次执行定向激励、边界值激励、翻转激励与随机激励。
// [经典用法]: 默认回归首跑用例（不传 +TC 时默认执行本用例），可通过 +TXN_NUM=<int> 动态控制规模。
// [使用指南]: 若 @@TOP_MODULE@@ 为带固定时钟周期延迟的时序模块，请将 build() 中的 dut_rm_comb
//            替换为 dut_rm_pipe #(.LATENCY(N)) 或您派生的自定义 RM 子类。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_TC_SANITY_SV
`define @@TOP_MODULE_UPPER@@_TC_SANITY_SV

class tc_sanity extends base_test;
    `DUT_REGISTER_TEST(tc_sanity)

    function new(string name = "tc_sanity");
        super.new(name);
    endfunction

    virtual function void build();
        string rm_type  = "comb";
        int    pipe_lat = 1;
        int    win_len  = 4;
        super.build();

        // Runtime RM selection (+RM_TYPE=comb|pipe|multi, +PIPE_LATENCY=<N>, +MULTI_WINDOW=<K>)
        void'($value$plusargs("RM_TYPE=%s", rm_type));
        void'($value$plusargs("PIPE_LATENCY=%d", pipe_lat));
        void'($value$plusargs("MULTI_WINDOW=%d", win_len));

        // TODO [用户修改]: 若 DUT 固定为 N 拍流水线，可将默认 rm_type 改为 "pipe" 或替换为自定义 RM 子类
        case (rm_type.tolower())
            "pipe": begin
                dut_rm_pipe #(1) p_rm = new("sanity_rm_pipe", pipe_lat);
                env.set_rm(p_rm);
            end
            "multi": begin
                dut_rm_multicycle #(4) m_rm = new("sanity_rm_multi", win_len);
                env.set_rm(m_rm);
            end
            default: begin
                dut_rm_comb c_rm = new("sanity_rm_comb");
                env.set_rm(c_rm);
            end
        endcase

        // Disable local backpressure in baseline sanity check
        env.drv.stall_cfg.stall_enable = 1'b0;
    endfunction

    virtual task run_stim();
        int unsigned n_dir, n_bnd, n_tog, n_rnd;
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
    endtask

endclass : tc_sanity

`endif // @@TOP_MODULE_UPPER@@_TC_SANITY_SV
