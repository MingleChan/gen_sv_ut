# EV02-02 · 非法规则定位拒绝、未审批脚本零执行与零 DUT 回填黄金

**通过**　受测提交 `e76e458f867c1f21a877db74f587a5b0a099e090`。Ubuntu 24.04 x86_64 · GCC 13.3.0 · Qt 6.4.2 (`offscreen`) · Icarus 12.0。

## 实测负例与安全边界验证

1. **未知字段拒绝**：录入 `sat_signed(a + unknown_sig, 13)`，定位到 `unknown_sig` 与列位置，返回 `UNKNOWN_FIELD` 且禁用执行按钮。
2. **隐式截断拒绝**：录入 `a + b` 绑定至 13-bit 有符号输出 `result`，检测到中间位宽 `14b` 超出目标位宽 `13b`，返回 `IMPLICIT_TRUNCATION` 并要求显式使用 `sat_signed`/`wrap_signed`，禁用执行按钮。
3. **非白名单函数拒绝**：录入 `eval(a + b, 13)`，定位非白名单函数名 `eval` 与列位置，返回 `NON_WHITELIST_FUNCTION` 并禁用执行按钮。
4. **外部 Python 脚本未授权零执行**：在 `ValidationToolsPanel` F11 `脚本黄金` 页加载带哨兵标记的 Python 脚本，取消/未勾选审批复选框时 `scriptGenerate` 与 `scriptCompare` 严格禁用，哨兵文件不存在（零脚本进程启动）。
5. **绝不从 DUT 实测自动修改黄金值**：受限表达式与 FIFO 模板严格仅读取用户独立输入行，与 DUT 输出通道完全隔离。

## 原始证据

- 完整 CTest 日志（8/8 通过）：[ctest-ev02.log](../EV02-01/ctest-ev02.log)
- 测试与实现：[ev02_rules_ui.cpp](../../../../../native/tests/ev02_rules_ui.cpp)、[rule_templates.cpp](../../../../../native/core/rule_templates.cpp)
