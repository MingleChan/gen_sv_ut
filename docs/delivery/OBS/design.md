# OBS 详细设计

依据 [spec.psv](../spec.psv) O01–O04。改动限于三个共享 SV 模板，沿用原生和 Python 生成器现有占位符。原有固定延迟、每种指令各自的 out_lat 和采样过滤规则保留。无需新增运行库。

## O01　显式绑定输出有效信号

在生成的 `tb/env/dut_protocol.sv` 的 `protocol0` 用户区内加入一行，示例顶层为 demo_alu。

```systemverilog
`define DEMO_ALU_SVUT_OUT_VALID valid_o
```

前缀随生成顶层的大写名称变化，模板在用户区上方给出相应示例。该定义在预处理时生效，无需执行 apply_ctrl_defaults。只支持一个高有效、单比特、可从 mon_cb 读取的普通端口标识符。两个静态函数共用绑定，`physical_valid_field()` 取得真实字段名，`physical_out_valid(vif)` 返回四态 logic。定义使用后撤销。拼错引脚会在编译时暴露。构造时拒绝非法字段名，采样时对位宽不为 1 的绑定执行 fatal。端口方向及业务含义由设计师确认。

默认字段名为空，monitor 不读物理引脚，不创建尾拍等待。复用原有用户区并保持其默认正文不变，避免旧更新器因新增区域而拒绝合并。仅承诺原有更新规则支持的区域内编辑，区域外冲突仍由生成器处理。配置 out_lat、is_kind_head 和输入握手仍按原协议执行。

## O02　独立逐拍比较

在 `dut_monitor.monitor_main_loop` 中先完成所有包首的到期登记，因此延迟 0 也可当拍到期。以 `due.exists(tick)` 得到一个期望有效位，在应用 `is_out_handshake` 之前逐工作拍读取物理值。空拍也检查。单个到期项使用对应 kind，多个同拍项共用一根 valid，通道按无唯一归属处理。无到期项或通道名不符合 V1 标识符约束时输出短横线。

| 到期 | 实测 | 结果 |
|---|---|---|
| 0 | 0 | 空拍正常 |
| 0 | 1 | EXTRA |
| 1 | 0 | MISSING |
| 1 | 1 | 到期正常 |
| 任意 | X 或 Z | VALID_X |

观察器不修改 claims。窗口外脉冲不产生事务，也不会移动任何截止拍。原有到期过滤条件仍决定是否向 SCB、覆盖率邮箱投递，默认过滤放行到期拍。因此物理缺失时即使旧路径采了数据，观察器也会独立拒绝整例。要求 valid 为 1 才采数据的工程仍可在 is_out_handshake 中显式门控。

## O03　四态、复位和周期

工作拍沿用 mon_cb 的 #1step 采样时序，复位激活或 ut_enabled 非确定 1 都不检查、不推进 tick。比较采用四态全等，先识别 X/Z，不将未知转换为二态。局部 sample_tick 在自增前保存，每个常规输出的 `out_txn.svut_cycle` 在投递前写为该值，包括观察关闭时。此处依赖 FIELD 包提供的事务元数据字段。扩展通道由自定义采样代码负责。

异步复位继续通过 env.on_reset 广播。monitor 清空到期表、尾拍和 tick，恢复后首工作拍是 C0。已记录的 valid_errors 保留到当前测试结束，复位不能消除失败。新测试重建 monitor。复位瞬间的完整线程调度需要支持虚接口和类的仿真器验证。

## O04　首错与收尾传播

`observe_valid` 每个错误拍累计一次，首次用 $display 直接输出以下格式。周期用十进制，EXP 与 ACT 为单比特十六进制，保留 x、z。无日志时间戳，单空格分隔，固定 TXN=-。

```text
[SVUT_ISSUE_V1] KIND=EXTRA CH=- TXN=- CYCLE=43 FIELD=valid_o EXP=0 ACT=1
```

每个 monitor 实例只打印首个物理错误。SCB 另有自己的首错与必检字段统计，OBS 不重复生成字段汇总。若 SCB 也失败，日志可能另有 SCB 事件，audit 取全日志时间顺序第一项。

每次已绑定观察将 valid_tail 设为本拍是否到期。最后一个到期拍后至少再取一个工作采样，连续到期则顺延。has_pending_out_windows 同时考虑到期表和尾拍。原 wait_drain 仍要求连续 8 个空闲检查再加 4 个安全拍，整个期间持续观察。错误计数不锁住排空。未绑定时不增加等待。提前停止且仍有绑定窗口或待采尾拍时，observer_ok 返回假，包括旁路 SCB 的情况。

`dut_env.check_and_report` 记录观察错误数和待排空状态，将观察结果与 SCB、日志和 SVA 结果相与。原 base_test.execute 接收结果，测试管理器继续传至 tb_top。超时仍由原流程报错。检查不覆盖环境线程停止后的输出，也不实现弹性握手或独立多根 valid。
