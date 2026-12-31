# GP03-01 · 能力到任务再到可见路径登记表与全量核对

**通过**　受测提交 `0cb7bc22923d3928fd2b1c920b05606dc864ccb7`。Ubuntu 24.04 x86_64 · GCC 13.3.0 · Qt 6.4.2 (`offscreen` / `xcb`) · Icarus 12.0 · Python 3.12。

## 核对结论

1. **92/92 v2 能力归属**：[gp03_registry.json](../../../gp03_registry.json) 与 [trace92.psv](../../../trace92.psv) 逐项对账，92/92 项完整登记，无遗漏、无重复。
   - **16/16 新增 ID**（`B02 P08 P09 P10 S13 S14 F10 F11 D08 D09 D10 C05 U05 E06 E07 E08`）逐条具备显式复核结论（`review_conclusion`）及真实 CTest 映射。
   - **核心引擎与构建内部项不单独造桌面按钮**：`B01 B02 T01 T02 T03 S04 E01 E03` 均标记 `target_type=内部`、`mapped_task_ids=[]` 且附明确排除理由。`gp03_gui_gate` 在真实运行窗口中核实 `E03` 无独立桌面按钮。
   - **现场项显式待验**：`V01`（商用 UVS/UVD 交叉验收）与 `V02`（真实 RTL 设计师试点）标记 `pending_site`，`B01` 干净目标机发行包归属 Wave 4 `EV06`（`pending_w4`）。
2. **33/33 设计师 GUI 任务零遗漏、零重复、零仅搜索/仅 CLI**：
   - 28/28 [routes.psv](../../../routes.psv) 冻结迁移路由 + 5/5 独立子视图任务（含本次补齐为 Zone 2 真实菜单项 `runSourceRouteAction` 的 `run.source`）全部通过真实 `Window::actionInventory()` 与 `Window::actionTargets()` 实时对账。
   - 已交付用户任务遗漏 = `0`，重复主归属 = `0`，只能搜索到 / 仅 CLI = `0`，`svutInvalidActionBindings` = `0`。
   - 26/26 [main.cpp](../../../../../native/cli/main.cpp) 顶层 CLI 子命令均映射到已交付 GUI 任务，无静默 CLI-only 漂移。
3. **B02 与 E03 专项回归**：
   - `legacy_freeze`（`tools/check_legacy_freeze.py`）：冻结旧 Python 生成器与模板快照 100% 匹配（见 [legacy-freeze.txt](legacy-freeze.txt)）。
   - `installed_native`：在无旧生成器源码的干净安装目录启动 `svut` / `svut-studio` 通过（CLI-only 与 GUI 两套构建均通过）。
   - `events_contract`（20.08s / 11.97s）与 `events_identity`（1.81s / 0.95s）：有界事件存储容量、损坏恢复与身份测试全部通过。

## 原始证据

- 机器校验登记表：[gp03_registry.json](../../../gp03_registry.json)
- 实时窗口导出快照：[live-inventory.json](live-inventory.json)（33/33 live targets + J1–J6 reachability + E03 non-button）
- 登记表与实时窗口对账结果：[registry-validation.json](registry-validation.json)
- 旧生成器冻结核验：[legacy-freeze.txt](legacy-freeze.txt)
- 校验脚本与测试：[check_gp03_registry.py](../../../../../tools/check_gp03_registry.py)、[gp03_gui_gate.cpp](../../../../../native/tests/gp03_gui_gate.cpp)
