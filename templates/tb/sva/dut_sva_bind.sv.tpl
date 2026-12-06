// =============================================================================
// [文件功能]: 将断言检查模块 dut_sva 非侵入式绑定 (bind) 至 @@TOP_MODULE@@。
// [经典用法]: 独立作为顶层编译单元列于 tb.f 中，无需修改任何 RTL 源码即可挂载断言。
// [使用指南]: 如需进一步绑定 DUT 内部子模块信号（白盒断言），可在本文件中新增 bind 语句。
// =============================================================================
`timescale 1ns/1ps

module dut_sva_bind;
    import dut_pkg::*;

    bind @@TOP_MODULE@@ dut_sva@@IF_PARAM_INST@@ u_dut_sva (
@@SVA_BIND_CONNS@@
    );

    // TODO [用户修改]: 若需观测 @@TOP_MODULE@@ 内部寄存器/FSM 状态，可在此扩展白盒断言绑定

endmodule : dut_sva_bind
