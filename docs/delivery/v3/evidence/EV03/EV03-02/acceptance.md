# EV03-02 · 缩减异常、重名防覆盖与缺依赖回退全量

**通过**　受测提交 `96bd63ac3f3e3aa009a1af836e36f9f398567ff9`。Ubuntu 24.04 x86_64 · GCC 13.3.0 · Qt 6.4.2 (`offscreen`) · Icarus 12.0。

## 实测负例验证

1. **缩减超时（`TIMEOUT`）不得标成功或保存**：
   - 将缩减状态置为 `TIMEOUT` 时，`ev03SaveBtn` 明确禁用；直接调用 `save_shrunk_regression()` 返回 `SHRINK_TIMEOUT` 并拒绝保存。
2. **失败签名漂移（`SIGNATURE_DRIFT`）不得标成功或保存**：
   - 修改缩减后失败字段 `result → other_port` 时，GUI 明确提示签名漂移且禁用保存按钮；底层引擎返回 `SIGNATURE_DRIFT`。
3. **重复用例名不覆盖且不重复注册**：
   - 再次点击保存同名用例 `tc_sat_pos_overflow_shrunk` 返回 `DUPLICATE_CASE_NAME`，磁盘上原有 `independent_expectation.json` 逐字节未被覆盖，`svut.regressions.json` 记录数仍为 1。
4. **影响依赖映射缺失明确提示并默认回退全量**：
   - 清空 `dependency_map` 后点击“计算受影响选测集合”，返回 `scope="full"`、`fallback_to_full=true`，自动覆盖全部 4 条用例并在 `ev03DepWarning` 明确提示“回退全量”。
5. **选测通过绝不显示全量通过**：
   - 局部选测全部通过时，`format_regression_verdict()` 返回 `verdict="SELECTIVE_PASS"`、`full_pass=false`，GUI 明确标注“局部选测通过（非全量通过 · 资格 LIMITED）”。

## 原始证据

- 完整 CTest 日志（6/6 通过）：[ctest-ev03.log](ctest-ev03.log)
- 实现与测试：[regression_preserve.cpp](../../../../../native/sim/regression_preserve.cpp)、[ev03_regression_panel.cpp](../../../../../native/gui/ev03_regression_panel.cpp)、[ev03_shrink_selective_ui.cpp](../../../../../native/tests/ev03_shrink_selective_ui.cpp)
