# EV03-01 · 失败缩减沉淀为可重放回归与按影响选测

**通过**　受测提交 `96bd63ac3f3e3aa009a1af836e36f9f398567ff9`。Ubuntu 24.04 x86_64 · GCC 13.3.0 · Qt 6.4.2 (`offscreen`) · Icarus 12.0。

## 实测验证项

1. **50 拍失败缩减为同签名 2 拍样本并持久化保存**：
   - 在 `ShrinkDialog` › `保存为回归用例与选测…`（`Ev03RegressionDialog`）中比对缩减前（50 拍）与缩减后（2 拍）完整失败签名一致（`source/kind/result/domain/channel/field/epoch/beat/width/expected/actual/mask`）。
   - 保存为回归用例 `tc_sat_pos_overflow_shrunk`（携带 `scenario_id=f4_50beat_sat_scene`、`seed=00042`、缩减输入与独立期望及关联修复记录 `hot-retest-fix-001`），写入 `svut.regressions.json` 与 `svut_regressions/tc_sat_pos_overflow_shrunk/`，且不重复注册。
2. **原始父失败文件只读保护与重启持久化**：
   - 保存前后原始 50 拍父失败日志 `parent_fail_50beats.log` 的 SHA-256 逐字节不变。
   - 重建全新 `Ev03RegressionDialog` 模拟重启 Studio，表格自动恢复 `tc_sat_pos_overflow_shrunk`、`f4_50beat_sat_scene`、`00042` 与 `50 → 2`。
3. **真实 Icarus 12 重放旧故障版与修复版**：
   - 使用已保存的缩减用例与独立期望实际编译仿真旧故障版 `sat_add13`（缺正饱和）：检出 `FAIL (MISMATCHES=1)`。
   - 重放修复版 F2 `sat_add13.sv`：检出 `PASS (MISMATCHES=0)`，按其 `LIMITED` 资格展示，不越权标正式签核。
4. **按变更影响选测**：
   - 变更 `rtl/sat_add13.sv` 时，选测计划精确包含全部已知受影响用例（`tc_sat_pos_overflow_shrunk`、`tc_sat_bounds`），排除无关用例 `tc_unrelated`。

## 原始证据

- 完整 CTest 日志（6/6 通过）：[ctest-ev03.log](ctest-ev03.log)
- 实现与测试：[regression_preserve.cpp](../../../../../native/sim/regression_preserve.cpp)、[ev03_regression_panel.cpp](../../../../../native/gui/ev03_regression_panel.cpp)、[ev03_shrink_selective_ui.cpp](../../../../../native/tests/ev03_shrink_selective_ui.cpp)
