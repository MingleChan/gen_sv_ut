// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的功能覆盖率收集器 (dut_cov)，自动针对解析出的所有标量与向量
//            输入/输出端口构建基础分布及全0/全1边界值 coverpoint。
// [经典用法]: 接收 Monitor 采样的有效握手事务并触发 cg_dut.sample()，仿真结束时打印覆盖率百分比。
// [使用指南]: 请在下方 TODO 标记处根据验证计划补充关键控制信号与状态之间的交叉覆盖率 (cross)。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_COV_SV
`define @@TOP_MODULE_UPPER@@_DUT_COV_SV

class dut_cov;
    string               name;
    dut_logger           log;
    mailbox #(dut_txn)   mon2cov_mbx;
    dut_txn              sample_txn;
    int unsigned         sampled_cnt = 0;

@@COV_HELPERS_BODY@@

    covergroup cg_dut;
        option.per_instance = 1;
        option.name         = "@@TOP_MODULE@@_cg";

@@COV_COVERPOINTS_BODY@@

        // TODO [用户修改]: 请根据验证计划在此补充关键输入模式、边界条件与反压握手的 cross 交叉覆盖
        // 参考写法:
        // cx_mode_corner: cross cp_op_mode, cp_data_i_corner;
    endgroup : cg_dut

    function new(
        string             name        = "dut_cov",
        mailbox #(dut_txn) mon2cov_mbx = null,
        dut_logger         log         = null
    );
        this.name        = name;
        this.mon2cov_mbx = mon2cov_mbx;
        this.log         = log;
        this.sample_txn  = new();
        this.cg_dut      = new();
    endfunction

    virtual function void on_reset();
        dut_txn dummy;
        while (mon2cov_mbx != null && mon2cov_mbx.try_get(dummy)) begin end
    endfunction

    virtual task run();
        dut_txn txn;
        forever begin
            mon2cov_mbx.get(txn);
            sample_txn  = txn;
            sampled_cnt++;
            cg_dut.sample();
        end
    endtask

    virtual function void report();
        $display("------------------------------------------------------------------------");
        $display("  [COVERAGE SUMMARY] Sampled Transactions: %0d | Functional Coverage: %0.2f%%",
                 sampled_cnt, cg_dut.get_inst_coverage());
        $display("------------------------------------------------------------------------");
    endfunction

endclass : dut_cov

`endif // @@TOP_MODULE_UPPER@@_DUT_COV_SV
