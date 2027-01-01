# EV04-01 · 未验证行为五态分类、预览补测与真实闭环

**通过**　受测提交 `b7f39b65fc04cb591f4a92b36bed74805418d787`。Ubuntu 24.04 x86_64 · GCC 13.3.0 · Qt 6.4.2 (`offscreen`) · Icarus 12.0。

## 实测验证项

1. **F6 FIFO 缺口（空读、满写、回卷）预览→生成→实跑闭环**：
   - 在覆盖工作区新增独立标签 `未验证行为`（`Ev04BehaviorsPanel`，挂载于 `coverageWorkspaceTabs` 索引 6，不破坏原有 0..5 索引）。
   - 选中 `fifo.empty_read` 预览草稿，界面明确说明“建议依据”与“对应独立检查”后生成定向补测用例 `tc_gap_fifo_empty_read_p_fifo_d4`。
   - 跳转至结果页后返回覆盖草稿页，原选中行为 `fifo.empty_read` 与预览内容完整保留。
   - 使用真实 Icarus 12 编译仿真参数化 `ev04_fifo`（深度 4），验证 `EV04_FIFO ERRS=0 EMPTY_READ=1 FULL_WRITE=1 WRAP=1` 后，三项行为均转为 `已验证`（功能检查 `3/3 (100.0%)`）。
2. **F2 `sat_add13.sv` 缺负饱和闭环**：
   - 选中 `arith.neg_saturation` 预览并生成定向补测草稿，使用真实 Icarus 12 编译仿真 F2 `rtl/sat_add13.sv`（`a=-3000, b=-2000`），实测 `EV04_NEGSAT SEEN=1 VER=1 ERRS=0`（输出 `-4096`），转为 `已验证`。
3. **代码覆盖与功能检查严格分列**：
   - `ev04FuncCoverageBadge` 与 `ev04CodeCoverageBadge` 独立计算与展示：功能检查 `2/2 (100.0%)` 与代码覆盖 `18/20 (90.0%)` 互不混淆；未采集代码覆盖时明确显示 `未采集`。

## 原始证据

- 完整 CTest 日志（5/5 通过）：[ctest-ev04.log](ctest-ev04.log)
- 实现与测试：[unverified_behaviors.cpp](../../../../../native/sim/unverified_behaviors.cpp)、[ev04_behaviors_panel.cpp](../../../../../native/gui/ev04_behaviors_panel.cpp)、[ev04_behaviors_ui.cpp](../../../../../native/tests/ev04_behaviors_ui.cpp)
