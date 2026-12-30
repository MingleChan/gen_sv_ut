# SVUT v2 快速上手与试用指南

> 使用 `implementation/ut-delivery-v3` 请先看 [Studio v3 快速上手](V3_QUICKSTART.md)。下文保留 v2 交付基线的安装步骤和原始入口，v3 的四区路径见 [界面对比](delivery/v3/UX_COMPARISON.md)。

本文档面向第一次试用 `implementation/ut-delivery-v2-dot` 分支的芯片设计工程师与验证工程师，提供从**编译构建、5 分钟 Blueprint 开箱体验、接入自定义 RTL、核心 v2 命令速查到完整自测**的一站式步骤。

---

## 1. 环境准备

### 最低依赖（仅 CLI + 本地轻量快跑）
- **C++20 编译器**：GCC 11+ / Clang 15+ / MSVC 2022（Visual Studio 17 2022）
- **构建工具**：CMake 3.24+、Ninja（或 Visual Studio）
- **Python**：Python 3.12+（运行测试套件时使用）
- **本地轻量仿真后端（推荐安装）**：Icarus Verilog 12.0（`iverilog` + `vvp`）

Ubuntu / Debian 示例：
```bash
sudo apt-get update
sudo apt-get install -y build-essential cmake ninja-build python3 iverilog
```

### 桌面工作台（SVUT Studio）依赖
- **Qt 6**（`Widgets`、`Concurrent`、`Test`）：**建议 Qt 6.5+**（Windows / 较新 Linux 发行版；Ubuntu 24.04 自带 Qt 6.4.2 存在已知 `QFormLayout` 弹窗兼容问题，建议桌面试用优先用 Qt 6.5+ 或 Windows）。

Ubuntu 安装示例（如需本地编译 GUI）：
```bash
sudo apt-get install -y qt6-base-dev
```

### 可选增强工具
- **商用 EDA**：UVS / UVD、VCS、Xcelium 等（用于 L3 正式回归与商用波形/覆盖率签核）
- **Verilator 5.054+**（开启 `-DSVUT_CLASS_BENCH=ON` 时用于受限 class 级仿真测试）
- **pyslang**（开启更完整的 SystemVerilog 静态解析与 `project-ir` 形式校验）

---

## 2. 拉取与编译

```bash
git clone https://github.com/MingleChan/gen_sv_ut.git
cd gen_sv_ut
git checkout implementation/ut-delivery-v2-dot
```

### 方式 A：Linux 编译（推荐 Release，速度快）

**仅 CLI（无 Qt 依赖）：**
```bash
cmake -S . -B build-cli -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DSVUT_GUI=OFF \
  -DSVUT_CLASS_BENCH=OFF
cmake --build build-cli -j
```

**完整版（CLI + Qt 6 Studio 桌面工作台）：**
```bash
cmake -S . -B build-gui -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DSVUT_GUI=ON \
  -DSVUT_CLASS_BENCH=OFF
cmake --build build-gui -j
```

编译产物位于构建目录内：
- `svut`：命令行主入口
- `svut-studio`：桌面工作台（与 `svut` 放在同一目录时，可直接通过 `svut --gui` 拉起）

### 方式 B：Windows (Visual Studio 2022)
可使用内置预设 [`CMakePresets.json`](../CMakePresets.json)：
```powershell
cmake --preset windows-x64 -DSVUT_GUI=ON -DCMAKE_PREFIX_PATH="C:\Qt\6.8.0\msvc2022_64"
cmake --build --preset windows-x64 --config Release
```

---

## 3. 五分钟开箱体验：运行内置 Blueprint 示例（无需商用 EDA）

SVUT v2 内置了 5 个端到端模块蓝图（均包含真实 RTL、Canonical IR、场景、独立轻量校验与故障注入变体）：
`alu-pipeline`、`rv-fifo`、`csr-datapath`、`round-robin-arbiter`、`external-sram`。

```bash
SVUT=./build-cli/svut   # 若编译了 GUI 版，改为 ./build-gui/svut

# 1. 查看 5 套内置 Blueprint 目录
"$SVUT" blueprint list

# 2. 生成正常版与故障注入版（目标目录必须是不存在的新目录）
"$SVUT" blueprint generate alu-pipeline /tmp/bp-alu-ok --variant normal
"$SVUT" blueprint generate alu-pipeline /tmp/bp-alu-fault --variant fault

# 3. 预览生成资产、IR、义务规则与限制声明
"$SVUT" blueprint preview /tmp/bp-alu-ok

# 4. 使用本地 Icarus 12.0 实际编译并运行
"$SVUT" blueprint run /tmp/bp-alu-ok
"$SVUT" blueprint run /tmp/bp-alu-fault
```

**预期现象：**
- `/tmp/bp-alu-ok` 返回 `status: "smoke_pass"`、`formal_signoff: false`（退出码 `0`），并在 `/tmp/bp-alu-ok/reports/run-1/` 下生成：
  - `simulation.log`（原始仿真日志，含成对 `[SVUT_BACKEND_V1]` / `[SVUT_BACKEND_END_V1]` 标记）
  - `simulation.log.provenance.json`（后端能力上限与 SHA-256 旁证）
  - `golden-light.sv`（实际生成的轻量校验台）
  - `quick.vcd`（真实波形，可直接用 GTKWave 或 Studio 内置微波形查看）
  - `result.json` 与 `HANDOFF.md`
- `/tmp/bp-alu-fault` 会精准捕获 RTL 注入缺陷，返回 `status: "fault_reproduced"`（退出码 `1`，故障复现不会伪装成通过）。

---

## 4. 启动桌面工作台（SVUT Studio）

如果编译了 `SVUT_GUI=ON`：

```bash
# 直接打开空工作台，或直接打开已有 UT 工程目录
./build-gui/svut --gui
./build-gui/svut --gui -o /tmp/my_ut_project

# 仅验证窗口可正常启动（CI/无头环境可配合 QT_QPA_PLATFORM=offscreen）
./build-gui/svut --gui --check-gui
```

在 Studio 中可以体验：
- **工程生成与配置**：导入 RTL、可视化绑定时钟/复位/弹性握手/CSR/外设响应/多时钟/Burst
- **轻量快跑与 Blueprint 面板**：一键运行本地 Icarus L1 快跑并查看非签核边界提示
- **信任状态栏（Trust HUD）与热重验**：实时显示 `formal_pass` / `smoke_pass` / `STALE` 状态，修改 RTL 后一键热重验
- **历史运行、失败聚类与内置微波形**：按失败签名聚类、查看 4-state 与期望/实测对比、双游标微波形（支持 ≤ 16 MiB 已校验 VCD 切片及降级采样/事务轨）

---

## 5. 接入自己的 RTL 模块

### 路径一：生成标准纯 SV 模块级 UT 工程（面向商用仿真器 / 完整 TB）

```bash
"$SVUT" -f examples/demo_alu.sv -m demo_alu -o /tmp/ut_demo_alu \
  --clk clk --rst rst_n --rst_pol low
```

生成完成后，终端会列出 **5 个 `[MUST-DO 必改项]`**（协议表 `tb/env/dut_protocol.sv` 与参考模型 `tb/env/dut_rm.sv`）以及可选扩展钩子。
在有商用仿真器（如 `uvs`）的环境下，进入 `/tmp/ut_demo_alu/sim`：
```bash
cd /tmp/ut_demo_alu/sim
make all                        # 编译 + 单用例仿真
make regress REGRESS_JOBS=4     # 并行多种子回归 + 强审计 + 历史绑定
make report                     # 生成含强审计裁决的 HTML 报告
```

RTL 端口变更后可安全增量更新（保留手改代码，冲突自动拦截）：
```bash
"$SVUT" -f path/to/updated_dut.sv -m demo_alu -o /tmp/ut_demo_alu --dry-run
"$SVUT" -f path/to/updated_dut.sv -m demo_alu -o /tmp/ut_demo_alu --update
```

### 路径二：建立 Canonical Project IR 并使用本地 Icarus L1 快跑

```bash
# 1. 创建 Canonical Project IR
"$SVUT" project-ir create examples/demo_alu.sv /tmp/ir_demo_alu \
  -m demo_alu --clk clk --edge posedge --rst rst_n --rst_pol low -P W=13

# 2. 检视 IR 与参数身份
"$SVUT" project-ir inspect /tmp/ir_demo_alu

# 3. 本地 Icarus L1 快跑（支持 alu / rv-echo 配置）
"$SVUT" backend quick /tmp/ir_demo_alu --profile alu
```

---

## 6. 核心 v2 CLI 命令速查

### 6.1 强审计与 Provenance 校验（E01 / E04）
```bash
# 查看各仿真器能力矩阵（参考上限，不替代本机可执行核验）
"$SVUT" backend matrix

# 独立审计仿真日志（未声明可信上下文时默认按 LIMITED，formal_pass=false）
"$SVUT" audit /tmp/bp-alu-ok/reports/run-1/simulation.log --json

# 显式指定 provenance 旁证（与同目录 .provenance.json 自动发现等效）
"$SVUT" audit /tmp/bp-alu-ok/reports/run-1/simulation.log \
  --provenance /tmp/bp-alu-ok/reports/run-1/simulation.log.provenance.json --json

# 输出 CI 用的 JUnit XML（含 execution/audit/qualification/formal_pass/smoke_pass/status 属性）
"$SVUT" audit /tmp/bp-alu-ok/reports/run-1/simulation.log --junit

# 正式可信上下文审计（如由商用 L3 回归管线调用）
"$SVUT" audit path/to/formal_sim.log --json --qualification FULL
```

> **防误报机制验证小实验**：如果把 `simulation.log` 第 1 行（`[SVUT_BACKEND_V1]`）删掉生成 `short.log`，再执行 `svut audit short.log --json`，系统会因检测到孤立 `[SVUT_BACKEND_END_V1]` 立即判为 `INVALID / MARKER_TRUNCATED / formal_pass=false`，绝不会升级为正式通过。

### 6.2 回归正式模式 vs 冒烟模式（E01）
- 默认（正式回归）：只有全部任务达到 `PASS`（`formal_pass=true`）才返回退出码 `0`；混入 `SMOKE_PASS` 将返回退出码 `1`，并在汇总行明确拆分 `PASS` / `SMOKE_PASS` / `UNCHECKED` / `FAIL` / `ERROR` / `TIMEOUT`。
- 显式冒烟回归：设置环境变量 `SVUT_SMOKE=1` 后，允许 `SMOKE_PASS` 以退出码 `0` 结束，且汇总行仍清晰标注 `SMOKE_PASS` 数量而非伪装成 `PASS`。

### 6.3 失败聚类、缓存解释、清单与证据包
```bash
# 解释编译缓存命中或重建的首个变更原因（E02）
"$SVUT" cache explain /tmp/ut_demo_alu/sim

# 历史回归失败聚类与基线对比（D08）
"$SVUT" triage --history /tmp/ut_demo_alu path/to/run_history.json [--baseline old.json]

# 校验运行清单（支持冻结的 v1 及承载 9 维身份与无损 64-bit/原文 seed 的 v2）
"$SVUT" manifest /tmp/ut_demo_alu run.json [--check saved_manifest.json]

# 导出与校验可复现证据包（E05）
"$SVUT" evidence plan /tmp/ut_demo_alu --receipt receipt.json --grade diagnostic
"$SVUT" evidence verify path/to/extracted_bundle
```

完整命令列表可随时运行 `"$SVUT" --help` 查看。

---

## 7. 运行自带测试与查看测试覆盖清单

```bash
# CLI 构建运行全部已注册测试（约 25s～2min，取决于是否 Release）
ctest --test-dir build-cli -j4 --output-on-failure

# GUI 构建运行桌面相关测试（无显示器时加 QT_QPA_PLATFORM=offscreen）
QT_QPA_PLATFORM=offscreen ctest --test-dir build-gui --output-on-failure \
  -R '^(test_inventory_contract|e01_entry_parity|mini_wave_ui|backend_quick_ui|blueprint_early_ui|trust_hud|run_summary|hot_reverify|triage_studio_sparse)$'
```

构建目录下会自动生成统一的测试登记清单 `svut-test-inventory.txt`：
- `REGISTERED`：当前构建已注册并执行的测试
- `NOT_REGISTERED`：因缺少可选依赖（如 `pyslang`、`SVUT_CLASS_BENCH=OFF`、未配置专用路径）而未注册的测试及明确原因与对应需求 ID
- `COVERAGE_MODE` / `ONSITE_ONLY`：双深度测试的实际深度以及需现场完成的 `V01` / `V02` 说明

---

## 8. 试用注意事项（当前已知边界）

1. **L1 轻量快跑 ≠ 商用正式签核**：Icarus 12.0 仅用于快速逻辑冒烟与 Blueprint 演示，不执行完整 class TB、SVA 与商用覆盖率，所有入口均会明确标记 `formal_pass: false` / `LIMITED`。
2. **微波形切片范围**：当前内置微波形（D10）仅直接切片 ≤ 16 MiB 的已校验 VCD；更大波形或 FST/USDB 需通过外部波形工具查看，无 VCD 时会自动降级为采样点或事务轨并明确提示。
3. **Qt 版本建议**：在 Linux 桌面实机试用时建议使用 **Qt 6.5+**；Ubuntu 24.04 系统仓库默认的 Qt 6.4.2 在部分 `QFormLayout` 弹窗中存在底层段错误。
4. **现场验收待补项**：商用 UVS/UVD 联调（`V01`）与真实在研模块设计师任务试点（`V02`）需在目标 EDA 环境中实测确认。
