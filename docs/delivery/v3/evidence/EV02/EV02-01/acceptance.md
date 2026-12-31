# EV02-01 · 受限期望表达式与 FIFO 策略模板（深度 1 / 3 / 16）

**通过**　受测提交 `e76e458f867c1f21a877db74f587a5b0a099e090`。Ubuntu 24.04 x86_64 · GCC 13.3.0 · Qt 6.4.2 (`offscreen`) · Icarus 12.0。

## 实测验证项

1. **受限算术规则 `sat_signed(a + b, 13)` 与 F2 人工表格逐笔一致**：
   - 在 `ValidationToolsPanel` › `规则与模板`（`Ev02RulesPanel`）中预览 `sat_signed(a + b, 13)`，精确推导中间位宽 `14-bit signed [-8192..8190]` 与目标输出边界 `13-bit signed [-4096..4095]`。
   - 4 行独立样本计算结果（`3000 IN_RANGE`、`4095 POS_SAT`、`-4096 NEG_SAT`、`-1 IN_RANGE`）与 F2 人工表格逐笔一致，并用真实 Icarus 12 编译仿真 `sat_add13.sv` 实测 `SAT_MISMATCHES=0 SEEN=4`。
2. **端口改名迁移与未确认绑定阻断**：
   - 将端口改名为 `a → in_a, b → in_b` 后，规则迁移为 `sat_signed(in_a + in_b, 13)` 且自动取消确认勾选；在未人工确认前 `ev02ExprRunBtn` 严格禁用，直接调用引擎返回 `UNCONFIRMED_BINDING`。人工确认后执行结果仍与人工表格逐笔一致。
3. **FIFO 深度 1、3、16 策略模板与真实 Icarus 仿真对账**：
   - 在 `Ev02RulesPanel` FIFO 策略页分别测试深度 `1`、`3`、`16`（策略 `simultaneous_push_pop` + `hold_zero` + `circular_modulo`），均触发满写、空读、同拍读写与指针回卷事件，并由真实 Icarus 12 编译仿真参数化 `ev02_fifo` 逐拍比对 `dout`/`full`/`empty`，实测 `FIFO_DEPTH_1_ERRS=0`、`FIFO_DEPTH_3_ERRS=0`、`FIFO_DEPTH_16_ERRS=0`。

## 原始证据

- 完整 CTest 日志（8/8 通过）：[ctest-ev02.log](ctest-ev02.log)
- 实现与测试：[rule_templates.cpp](../../../../../native/core/rule_templates.cpp)、[ev02_rules_panel.cpp](../../../../../native/gui/ev02_rules_panel.cpp)、[ev02_rules_ui.cpp](../../../../../native/tests/ev02_rules_ui.cpp)
