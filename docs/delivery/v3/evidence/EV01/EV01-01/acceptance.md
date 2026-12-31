# EV01-01 · 接口演进影响分析与已有工程 CSR / 外设响应器再编辑

**通过**　受测提交 `632fb6a48c417f37172e8cb69acac7a205ffd475`。Ubuntu 24.04 x86_64 · GCC 13.3.0 · Qt 6.4.2 (`offscreen`) · Python 3.12。

## 实测验证项（F6 三类工程）

1. **定延迟数据通路工程（含手写 `dut_rm.sv` `USER_CODE_BEGIN: rm0` 逻辑与历史记录）**：
   - **位宽变更（13b → 16b）**：`Ev01EvolutionDialog` 映射到 `tb/env/dut_rm.sv` 实际引用（`file:line:col`），预览差异后原子应用，实测耗时 `61 ms`（远小于 ≤3 分钟要求）。重开工程核对 `svut.project.json` 端口位宽更新为 `16`，手写 RM 逻辑与运行历史原样保留。
   - **端口改名（`a → in_a`）与新增输出（`overflow_o`）及延迟迁移（`2` 拍）**：未人工勾选 `ev01RenameCheck_a` 前，改名绝不自动替换且应用按钮保持禁用；新增输出 `overflow_o` 在 `ev01UnconfiguredLabel` 中显式列为未配置；人工勾选确认并设置延迟后预览并应用，手写 RM 与运行历史完整保留。
2. **CSR 控制面双通道工程（P09）**：
   - 在已有工程通过专用表单（`ev01CsrTab`）直接从 `svut.project.json` 载入 `apb4`、`effect_delay=2` 及 `mode.bias` 字段，修改为 `effect_delay=4`、`reset=0x3`，经预览差异并确认保存，重开后配置持久化且手写 RM 与运行历史不丢。
3. **外设响应器工程（P10）**：
   - 在已有工程通过专用表单（`ev01RespondersTab`）直接载入 `mem0`（`sram`、`depth=5`、`read_latency=1`、`collision=read_first`），修改为 `depth=8`、`read_latency=2`、`collision=write_first`，经预览并确认保存，重开后持久化且手写 RM 与运行历史不丢。

## 原始证据

- 完整 CTest 日志（9/9 通过）：[ctest-ev01.log](ctest-ev01.log)
- 测试与实现代码：[ev01_evolution_ui.cpp](../../../../../native/tests/ev01_evolution_ui.cpp)、[ev01_evolution_dialog.cpp](../../../../../native/gui/ev01_evolution_dialog.cpp)、[project_ir.cpp](../../../../../native/core/project_ir.cpp)、[impact.cpp](../../../../../native/core/impact.cpp)
