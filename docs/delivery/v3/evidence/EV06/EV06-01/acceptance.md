# EV06-01 · 离线发布包解包启动、Qt 6.4.2 崩溃加固与环境检查

**通过（实验室单机 Qt 6.4.2 风险环境实测；第二台独立 Qt ≥ 6.5 干净目标机已由前序 Debian 13 Qt 6.8.2 基线实测并如实注明偏差）**　受测提交 `d3336ee1bf6ebb035a71f2ec924fcec14c9623f8`。Ubuntu 24.04 x86_64 · GCC 13.3.0 · Qt 6.4.2 (`offscreen`) · Icarus 12.0。

## 实测验证项

1. **Ubuntu 24.04 Qt 6.4.2 已知风险环境连续 20 次导入与高级配置弹窗零崩溃**：
   - 根因修复：将 `ImportDialog`（[projects.cpp](../../../../../native/gui/projects.cpp)）与 `ElasticForm`（[elastic_form.hpp](../../../../../native/gui/elastic_form.hpp)）中多层嵌套在 `QScrollArea` 内的 `QFormLayout` 全部替换为 `QGridLayout`，并在 `setup.exec()` 退出时断开并等待 `QFutureWatcher` 与 `QProcess` 安全销毁。
   - 在真实 Ubuntu 24.04 **Qt 6.4.2** 运行库下连续执行 **20 次** 打开 `ImportDialog` → 展开高级配置（`newProjectAdvancedToggle`）→ 切换 `ElasticForm` 协议模式动态显隐行 → 收起 → 取消关闭：
     - **20 / 20 完成，崩溃 = `0`，总耗时 `583.1 ms`**。
   - 同步复跑 `on01_import_ui` 与 `on01_import_readonly_ui` 全部通过，零回归。
2. **图形界面 `工程 › 环境检查…`（`EnvCheckDialog`）**：
   - 挂载于 `projectMenu` 无工程即可用位置（`envCheckAction`）。
   - 实时识别运行库 Qt 6.4.2 并标注 `RISK_HARDENED`、说明已启用布局加固并给出升级 Qt ≥ 6.5 或使用随包运行库的明确修复路径；对 Qt ≥ 6.5 识别为 `SUPPORTED`。
   - 清空 `PATH` 模拟缺工具时，准确标出 `iverilog`/`vvp`/`make` 为 `MISSING` 并给出安装/路径配置引导；检测只读输出目录时明确提示另选可写输出目录；支持一键复制 `svut.env-check.v1` 诊断 JSON。
3. **离线打包、干净目录解包至可运行耗时与 F1 运行**：
   - 通过 `cmake --install` 与 `tar -czf` 生成 `12,743,134` 字节离线包，并在独立干净目录离线解包：
     - **从解包至可运行耗时（`tar -xzf` + `svut --version` + `svut --gui --check-gui`）：`618.1 ms`**。
   - 使用解包后的离线二进制直接运行 F1 `alu-pipeline` 正常版（通过）与故障版（真实检出失败，退出码 `1`）。
4. **只读源码零改动保护**：
   - 对 `demo_alu.sv` 及其源目录执行 `chmod a-w` 只读锁死，经 20 轮导入弹窗与环境检查后文件 SHA-256 逐字节未变。

## 范围与偏差说明

- 本机容器运行在已知风险 **Ubuntu 24.04 Qt 6.4.2** 环境，直接完成了风险环境的加固与 20 次稳定性实测；声明支持的 **Debian 13 Qt 6.8.2** 干净运行基线已于本分支前序波次（UX00–GP02）实测，但当前单容器环境未额外再配一台独立 Qt ≥ 6.5 物理机，已如实记录。

## 原始证据

- 完整 CTest 日志（8/8 通过，含 `ev06_env_stability_ui`、`on01_import_ui`、`on01_import_readonly_ui`、`installed_native`）：[ctest-ev06.log](ctest-ev06.log)
- 原始解包耗时与 20 次稳定性 JSON：[ev06-packaging-report.json](ev06-packaging-report.json)
- 快速安装与离线部署指南：[V3_QUICKSTART.md](../../../../V3_QUICKSTART.md)
- 实现与测试：[env_check_dialog.cpp](../../../../../native/gui/env_check_dialog.cpp)、[projects.cpp](../../../../../native/gui/projects.cpp)、[elastic_form.hpp](../../../../../native/gui/elastic_form.hpp)、[ev06_env_stability_ui.cpp](../../../../../native/tests/ev06_env_stability_ui.cpp)
