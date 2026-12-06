// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的中心化验证包 (dut_pkg)，统一管理外部包导入、
//            DUT 参数声明、DPI-C 黄金模型接口预留以及所有验证组件与测试用例的 `include。
// [经典用法]: 作为单一编译单元列在 tb.f 中；新增测试用例 tc_xxx.sv 时只需在本包末尾追加
//            一行 `include "tc_xxx.sv"，即可通过自注册机制直接由 +TC=tc_xxx 调度运行。
// [使用指南]: 1. 若启用 C/C++ 黄金参考模型，请取消或编译时定义 +define+USE_DPI_C_MODEL 并完善函数签名；
//            2. 所有在此包内 `include 的文件严禁再次单独添加到 tb.f，以免引发重复编译冲突。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_PKG_SV
`define @@TOP_MODULE_UPPER@@_DUT_PKG_SV

package dut_pkg;

    // -------------------------------------------------------------------------
    // 1. External RTL Package Imports (Auto-Extracted)
    // -------------------------------------------------------------------------
@@PKG_IMPORTS@@

    // -------------------------------------------------------------------------
    // 2. DUT Parameter & Localparam Mirrors (Auto-Extracted)
    // -------------------------------------------------------------------------
@@PKG_PARAM_DECLS@@

    // -------------------------------------------------------------------------
    // 3. Parameterized Virtual Interface Typedef
    // -------------------------------------------------------------------------
    typedef virtual dut_if@@IF_PARAM_INST@@ dut_vif_t;

    // Shared SVA Error Counter (Participates in dut_env::check_and_report PASS/FAIL Verdict)
    static int unsigned g_sva_err_cnt = 0;

    function automatic void report_sva_error(string sva_name, string msg);
        g_sva_err_cnt++;
        $error("[SVA][%s] %s", sva_name, msg);
    endfunction

    // -------------------------------------------------------------------------
    // 4. DPI-C Golden Reference Model Interface Reservation
    // -------------------------------------------------------------------------
    // TODO [可选]: 若需接入 C/C++ 算法参考模型，请在编译命令中加上 +define+USE_DPI_C_MODEL
    // 并根据实际 C 函数原型调整参数类型（如 int unsigned / bit / openArray 等）
`ifdef USE_DPI_C_MODEL
    import "DPI-C" context function int c_@@TOP_MODULE@@_golden_calc(
        input  int unsigned in_data,
        output int unsigned exp_data
    );
`endif

    // -------------------------------------------------------------------------
    // 5. Verification Environment & Testcase Class Includes (Dependency Order)
    // -------------------------------------------------------------------------
    `include "dut_logger.sv"
    `include "dut_txn.sv"
    `include "dut_protocol.sv"
    `include "dut_driver.sv"
    `include "dut_stim_lib.sv"
    `include "dut_monitor.sv"
    `include "dut_rm.sv"
    `include "dut_scb.sv"
    `include "dut_cov.sv"
    `include "dut_env.sv"

    `include "base_test.sv"
    `include "dut_test_mgr.sv"
    `include "tc_sanity.sv"
    `include "tc_backpressure.sv"
    // TODO [可选]: 新增自定义测试用例文件时，请在此处追加 `include "tc_your_case.sv"

endpackage : dut_pkg

`endif // @@TOP_MODULE_UPPER@@_DUT_PKG_SV
