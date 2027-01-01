# EV04-02 · 重复去重、参数隔离、取消/漏检阻断与缺文件不报 0%

**通过**　受测提交 `b7f39b65fc04cb591f4a92b36bed74805418d787`。Ubuntu 24.04 x86_64 · GCC 13.3.0 · Qt 6.4.2 (`offscreen`) · Icarus 12.0。

## 实测负例验证

1. **相同用例重复生成与重复样本去重不多计**：
   - 连续两次点击生成 `fifo.empty_read` 定向补测用例，第二次返回 `DUPLICATE_DEDUPED` 且总用例数保持 `1`。
   - 同一 `run_id` 的重复观测合并后自动去重，`verified_hits` 保持 `1` 而不累加为 `2`。
2. **仅有命中无检查不得关闭（归类为“漏检”）**：
   - `stimulated_hits=2, verified_hits=0` 合并后归类为 `漏检`（`MissedCheck`），返回 `CLOSURE_BLOCKED`（`HIT_ONLY_NO_CHECK`），绝不转 `已验证`。
3. **已取消测点不得关闭缺口**：
   - `cancelled=true` 的观测返回 `CANCELLED_POINT` 并保持 `未触达`，不得关闭缺口。
4. **不同参数组严格隔离不串组**：
   - 将 `p_fifo_d16`（DEPTH=16）的覆盖观测合并到 `p_fifo_d4`（DEPTH=4）目录时，返回 `PARAMETER_GROUP_MISMATCH` 并拒绝串组，`fifo.wrap` 保持 `未触达`。
5. **缺覆盖文件显示“未采集”且绝不显示 `0%` 达成**：
   - 覆盖文件缺失时（`functionalFilePresent=false, codeCovFilePresent=false`），返回 `NO_COVERAGE_FILE`，行为重置为 `未配置`，两栏均显示 `未采集`（`percent == std::nullopt`，文本不含 `0%`）。

## 原始证据

- 完整 CTest 日志（5/5 通过）：[ctest-ev04.log](ctest-ev04.log)
- 实现与测试：[unverified_behaviors.cpp](../../../../../native/sim/unverified_behaviors.cpp)、[ev04_behaviors_panel.cpp](../../../../../native/gui/ev04_behaviors_panel.cpp)、[ev04_behaviors_ui.cpp](../../../../../native/tests/ev04_behaviors_ui.cpp)
