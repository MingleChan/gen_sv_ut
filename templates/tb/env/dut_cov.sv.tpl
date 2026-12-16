// [文件功能]: 模块 @@TOP_MODULE@@ 的输入/输出解耦功能覆盖率收集器 (dut_cov)，拆分为独立的
//            cg_in（输入有效握手沿采样）与 cg_out（输出有效握手沿采样），消除流水线延迟导致的采样错位。
// [经典用法]: 分别接收 Monitor 投递的有效输入事务与有效输出事务并独立触发采样，结束时汇总打印覆盖率。
// [使用指南]: 请在下方 TODO 标记处根据验证计划补充关键控制信号、状态与极值之间的交叉覆盖率 (cross)。
`ifndef @@TOP_MODULE_UPPER@@_DUT_COV_SV
`define @@TOP_MODULE_UPPER@@_DUT_COV_SV

class dut_cov;
    string               name;
    dut_logger           log;
    mailbox #(dut_txn)   mon2cov_in_mbx;
    mailbox #(dut_txn)   mon2cov_out_mbx;
    dut_txn              sample_in_txn;
    dut_txn              sample_out_txn;
    int unsigned         sampled_in_cnt  = 0;
    int unsigned         sampled_out_cnt = 0;

    string bin_file;
    bit collect_bins;
@@COV_HIT_DECLS@@

@@COV_HELPERS_BODY@@

    covergroup cg_in;
        option.per_instance = 1;
        option.name         = "@@TOP_MODULE@@_cg_in";

@@COV_IN_COVERPOINTS_BODY@@

        // TODO [可选]: 请根据验证计划在此补充输入模式与数据边界的 cross 交叉覆盖
        // 参考写法:
        // cx_mode_corner: cross cp_op_mode, cp_data_i_corner;
    endgroup : cg_in

    covergroup cg_out;
        option.per_instance = 1;
        option.name         = "@@TOP_MODULE@@_cg_out";

@@COV_OUT_COVERPOINTS_BODY@@
    endgroup : cg_out

    function new(
        string             name            = "dut_cov",
        mailbox #(dut_txn) mon2cov_in_mbx  = null,
        mailbox #(dut_txn) mon2cov_out_mbx = null,
        dut_logger         log             = null
    );
        this.name            = name;
        this.mon2cov_in_mbx  = mon2cov_in_mbx;
        this.mon2cov_out_mbx = mon2cov_out_mbx;
        this.log             = log;
        this.sample_in_txn   = new();
        this.sample_out_txn  = new();
        collect_bins = $value$plusargs("UT_BIN_FILE=%s", bin_file);
        this.cg_in           = new();
        this.cg_out          = new();
    endfunction

    virtual function void on_reset();
        dut_txn dummy;
        while (mon2cov_in_mbx  != null && mon2cov_in_mbx.try_get(dummy))  begin end
        while (mon2cov_out_mbx != null && mon2cov_out_mbx.try_get(dummy)) begin end
    endfunction

    virtual task run();
        fork
            sample_in_loop();
            sample_out_loop();
        join
    endtask

    virtual task sample_in_loop();
        dut_txn txn;
        forever begin
            mon2cov_in_mbx.get(txn);
            sample_in_txn = txn;
            sampled_in_cnt++;
            cg_in.sample();
            if (collect_bins) begin
@@COV_IN_HITS@@
            end
        end
    endtask

    virtual task sample_out_loop();
        dut_txn txn;
        forever begin
            mon2cov_out_mbx.get(txn);
            sample_out_txn = txn;
            sampled_out_cnt++;
            cg_out.sample();
            if (collect_bins) begin
@@COV_OUT_HITS@@
            end
        end
    endtask

    virtual function void report();
        $display("------------------------------------------------------------------------");
        $display("  [COVERAGE SUMMARY] IN Sampled: %0d (%0.2f%%) | OUT Sampled: %0d (%0.2f%%)",
                 sampled_in_cnt, cg_in.get_inst_coverage(),
                 sampled_out_cnt, cg_out.get_inst_coverage());
        if (collect_bins) begin
            int fd;
            // +TC=all creates a fresh collector for each test in this process.
            fd = $fopen(bin_file, "a");
            if (fd != 0) begin
                $fdisplay(fd, "BEGIN @@COV_POINT_COUNT@@");
@@COV_HIT_REPORT@@
                $fdisplay(fd, "END");
                $fclose(fd);
            end else $warning("Cannot write coverage bins: %s", bin_file);
        end
        $display("------------------------------------------------------------------------");
    endfunction

endclass : dut_cov

`endif // @@TOP_MODULE_UPPER@@_DUT_COV_SV
