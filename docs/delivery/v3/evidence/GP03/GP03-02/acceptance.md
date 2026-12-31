# GP03-02 · 负例拦截、两套构建回归、CTest/CI 接入与 J1–J6 点击预算

**通过**　受测提交 `0cb7bc22923d3928fd2b1c920b05606dc864ccb7`。Ubuntu 24.04 x86_64 · GCC 13.3.0 · Qt 6.4.2 (`offscreen` / `xcb`) · Icarus 12.0 · Python 3.12。

## 负例拦截验证（三类必检 + 源码漂移）

通过 `tools/check_gp03_registry.py --live-inventory ... --self-test-mutations` 与 `gp03_gui_gate` 实时窗口变异测试逐项验证（原始 JSON 见 [mutations-report.json](mutations-report.json)）：

| 负例编号 | 注入缺陷 | 期望定位 ID | 实测结果 |
| --- | --- | --- | --- |
| 1a | 新增仅 CLI 用户任务（`requires_gui=true`, `surface=cli-only`） | `cli.new_user_feature` / `cli.gp03_unbacked` | 拦截并精确报出 ID |
| 1b | 向临时副本 `native/cli/main.cpp` 注入未登记顶层 CLI 子命令 | `new-cli-only-feature` | 拦截并精确报出命令名 |
| 2a | 删除显式 GUI 导航入口（改为 `search-only`） | `check.table` | 拦截并精确报出 ID |
| 2b | 清空主路径并从实时 `Window::actionTargets()` 移除目标 | `run.open` | 拦截并精确报出 ID |
| 3a | 制造重复 `task_id` 副本 | `result.verify` | 拦截并精确报出 ID |
| 3b | 制造重复 `primary_path` 主归属副本 | `result.verify_dup` | 拦截并精确报出 ID |

恢复干净登记表与实时窗口后，基线与恢复后校验均返回退出码 `0`（`error_count=0`）。

## CTest 与 CI 接入

- `CMakeLists.txt` 与 `cmake/TestLayers.cmake` 已注册：`gp03_registry_gate`（`native` 标签，CLI-only 与 GUI 两套构建均运行）、`gp03_gui_gate` 与 `gp03_live_registry_parity`（`studio` 标签，GUI 构建运行并校验实时窗口导出）。
- `test_inventory_contract` 通过（0 未解释缺口）。
- `.github/workflows/native.yml` 已接入 `GP03 delivery registry and negative-mutation gate` 步骤。

## 两套构建与既有回归

1. **CLI-only 独立构建（`.work/cli-only`, `-DSVUT_GUI=OFF`）**：
   - `ctest -L "^(native|sv_component|legacy_compat)$"`：**90/92 通过**（含 `gp03_registry_gate`、`events_contract`、`events_identity`、`legacy_freeze`、`installed_native`、`test_inventory_contract`、`table_check_contract`、`audit_contract`、`blueprint_early_contract`、`blueprint_full_contract`、`fault_lab` 等）。
   - 环境受限如实记录：当前容器不允许 `mount --bind /proc` 创建私有挂载命名空间，导致 `regress_policy_mapped_authority`（Skipped）和 `formal_authority_provider_namespace`（Failed, exit 32）受限；与 ON03/ON04/GP01 记录一致，未将受限项计为通过。
2. **GUI 构建（`.work/release`, `-DSVUT_GUI=ON`）**：
   - 核心与 GUI 回归通过：`gp03_registry_gate`、`gp03_gui_gate`、`gp03_live_registry_parity`、`action_routes`、`ux01_action_contract`、`ux02_navigation_contract`、`ux04_bulk_contract`、`run_primary_budget`、`blueprint_early_ui`、`hot_reverify`、`validation_tools_ui`、`gp01_verify_ui`、`gp02_audit_ui`、`on02_negative_ui_contract`、`on02_table_tool_repair`、`events_contract`、`events_identity`、`legacy_freeze`、`installed_native`、`test_inventory_contract` 全部通过。
   - `on03_gui_policy_contract` 在 1920×1080 Xvfb (`QT_QPA_PLATFORM=xcb`) 下实测退出码 `0` 通过（Qt 6.4.2 `offscreen` 插件不支持 `raise()` / 键盘抓取导致 `offscreen` 聚焦校验受限，已在环境记录中如实说明）。

## J1–J6 实时 GUI 入口与点击预算核验

`gp03_gui_gate` 在真实窗口中实测 6 条核心路径均存在可见鼠标入口且无断头路（原始记录见 [live-inventory.json](../GP03-01/live-inventory.json)）：
- **J1 Blueprint**：空态 `overviewExamples` → `blueprintQuickRun`（1–2 次点击启动，预算 ≤3 步）。
- **J2 自有 DUT 表格期望**：`测试用例` → `tableCheckOpen`（2 次点击直达，消除 v2 中断）。
- **J3 首错定位**：`结果 › 首错`（1 次导航，预算 ≤2 次）。
- **J4 热复测**：`hotReverifyToggle`（1 次点击，预算 ≤2 次）。
- **J5 双端移交**：发送端 `exportRouteAction` + 接收端空态/全局 1 次点击 `standaloneVerifyBtn` / `文件 › 核验证据包`（消除 v2 接收端中断）。
- **J6 扫参/SVA/独立审计**：`parameterSweepAction`、`protocolAssertionsAction`、以及空态/全局 1 次点击 `standaloneAuditBtn` / `文件 › 审计外部日志`（消除 v2 审计中断）。
