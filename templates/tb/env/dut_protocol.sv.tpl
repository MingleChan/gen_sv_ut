// =============================================================================
// [文件功能]: 模块 @@TOP_MODULE@@ 的集中式协议适配文件 (dut_protocol)，统一收口控制信号默认值、
//            下游反压驱动、上游反压判定、输入/输出有效握手及流水线冻结条件。
// [经典用法]: 用户只需修改本文件与 dut_rm.sv 即可完成协议适配，无需改动 dut_if / dut_driver /
//            dut_monitor / dut_stim_lib 等底层组件（信号约定：drv_cb 只写，mon_cb 只读）。
// [使用指南]: 1. 纯组合逻辑或无物理 valid/stall 的流水线模块保持默认实现即可直接运行；
//            2. 含自定义握手/反压引脚的模块，请按下方 5 个 [必改] 钩子填入实际端口名。
// =============================================================================
`ifndef @@TOP_MODULE_UPPER@@_DUT_PROTOCOL_SV
`define @@TOP_MODULE_UPPER@@_DUT_PROTOCOL_SV

class dut_protocol;

    // 1. 控制信号默认工作态规整（自动作用于随机、定向、边界、翻转、突发等全部激励）
    static function void apply_ctrl_defaults(dut_txn txn);
        // TODO [必改]: 若输入端口含 valid / en / stall / ready 等控制信号，请在此固定其有效工作电平
        // 参考写法:
        // txn.valid_i     = 1'b1;
        // txn.stall_i     = 1'b0;
        // txn.out_ready_i = 1'b1;
    endfunction

    // 2. 下游反压输入引脚驱动（由 Driver 反压线程调用，且自动覆盖同拍普通数据驱动，无需改 dut_driver）
    static task automatic drive_stall(dut_vif_t vif, bit stall_val);
        // TODO [必改]: 若 DUT 含下游反压输入引脚，请在此驱动（例如: vif.drv_cb.stall_i <= stall_val; 或 vif.drv_cb.out_ready_i <= ~stall_val;）
        vif.drv_cb.ut_soft_stall <= stall_val;
    endtask

    // 3. 上游输入反压判定（返回 1'b1 表示当前拍被反压，Driver 将保持当前输入信号不变并挂起下一笔激励）
    static function bit is_backpressured(dut_vif_t vif);
        // TODO [必改]: 请填入输入侧被反压的判定条件（例如: (vif.mon_cb.ready_o === 1'b0) || (vif.mon_cb.stall_i === 1'b1)）
        return (vif.mon_cb.ut_soft_stall === 1'b1);
    endfunction

    // 4. 流水线全局冻结判定（供无 valid_o 的延迟移位链及 dut_rm_pipe 同步冻结使用）
    static function bit is_pipeline_stalled(dut_vif_t vif);
        // TODO [必改]: 若流水线受下游反压引脚冻结，请填入对应条件（例如: vif.mon_cb.stall_i === 1'b1）
        return (vif.mon_cb.ut_soft_stall === 1'b1);
    endfunction

    // 5. 输入侧有效握手判定（仅在数据真正被 DUT 接收的有效拍返回 1'b1）
    static function bit is_in_handshake(dut_vif_t vif);
        // TODO [必改]: 若有输入有效信号请替换为实际条件（例如: (vif.mon_cb.valid_i === 1'b1) && !is_backpressured(vif)）
        return ((vif.mon_cb.ut_slot_active === 1'b1) && !is_backpressured(vif));
    endfunction

    // 6. 输出侧有效握手判定（auto_out_fire 已根据 set_out_latency(N) 自动计算无 valid_o 时的延迟有效拍）
    static function bit is_out_handshake(dut_vif_t vif, bit auto_out_fire);
        // TODO [必改]: 若 DUT 有物理输出有效信号请替换（例如: (vif.mon_cb.valid_o === 1'b1) && !is_pipeline_stalled(vif)）；无输出 valid 信号时保持 return auto_out_fire; 即可
        return auto_out_fire;
    endfunction

endclass : dut_protocol

`endif // @@TOP_MODULE_UPPER@@_DUT_PROTOCOL_SV
