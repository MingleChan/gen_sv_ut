// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的 SystemVerilog Assertions (SVA) 协议与未知态检查模块。
// [经典用法]: 通过 dut_sva_bind.sv 无侵入式绑定到 DUT 顶层，实时监测输出信号 X/Z 态、
//            反压期间握手信号稳定性及自定义时序协议。
// [使用指南]: 1. 本文件已自动生成复位释放后的输出信号去 X/Z 断言与基础反压保持断言；
//            2. 请在下方 TODO 标记处根据具体设计规格补充流水线延迟、FIFO 满空等协议断言。
// =============================================================================
`timescale 1ns/1ps

module dut_sva @@IF_PARAM_DECL@@(
@@SVA_PORT_DECLS@@
);
@@PKG_IMPORTS@@

    // -------------------------------------------------------------------------
    // 1. Auto-Generated Output X/Z & Backpressure Stability Assertions
    // -------------------------------------------------------------------------
@@SVA_AUTO_CHECKS@@

    // -------------------------------------------------------------------------
    // 2. Custom Protocol Assertions & Cover Properties
    // -------------------------------------------------------------------------
    // TODO [用户修改]: 请根据 @@TOP_MODULE@@ 的具体时序协议补充自定义 SVA 断言与覆盖点
    // 参考写法:
    // property p_req_ack_latency;
    //     @(posedge @@CLK_NAME@@) disable iff (@@SVA_DISABLE_EXPR@@)
    //     (valid_i && ready_o) |-> ##[1:4] valid_o;
    // endproperty
    // a_req_ack_latency: assert property (p_req_ack_latency)
    //     else $error("[SVA] Protocol latency violation at %0t", $time);

endmodule : dut_sva
