# UX00-03：两套基线构建与验证

**基线 c76e597534d13a00383d32b4988d3e9a53d9a8e6。** 本记录只冻结 V3 改动前的环境和风险，不是 V3 新需求或现场签核的通过结论。

| 构建 | 构建退出码 | 登记 | 实跑通过 | 失败 | 跳过 | 登记未跑 | 未登记 | CTest 退出码 |
| -- | --: | --: | --: | --: | --: | --: | --: | --: |
| CLI | 0 | 81 | 81 | 0 | 0 | 0 | 120 | 0 |
| GUI | 0 | 155 | 155 | 0 | 0 | 0 | 46 | 0 |

登记与实际命令、CTest XML 已逐名对账。CLI、GUI 各自 201 项条件目录一致；重复列出的公共内核试验不相加。完整登记和各项环境/深度见 [复跑说明](reproduce.md)、[CLI inventory](cli-inventory.txt)、[GUI inventory](gui-inventory.txt)。两套独立 CMake 构建均源码不变；CLI 入口的动态库清单无 Qt。

| 记录 | CLI | GUI |
| -- | -- | -- |
| 独立构建 | [stdout/stderr](cli-build.log) | [产品](gui-product-build.log)／[含测试全构建](gui-all-build.log) |
| 测试名称 | [CTest-N](cli-ctest-list.txt)／[JSON](cli-discovery.json) | [CTest-N](gui-ctest-list.txt)／[JSON](gui-discovery.json) |
| 实际运行 | [原始汇总](cli-ctest.log)／[JUnit](cli-ctest.xml)／[逐测记录](cli-ctest-verbose.log) | [原始汇总](gui-ctest.log)／[JUnit](gui-ctest.xml)／[逐测记录](gui-ctest-verbose.log) |
| 对账统计与未注册原因 | [CLI](cli-reconciled.json) | [GUI](gui-reconciled.json) |

## 基线精度和限制

- class 未启用。GUI 有 46 个依赖 class 的 CTest 名称未注册；CLI 有 88 个 Qt 限定名称与 32 个 class 限定名称未注册（按首要缺失原因分类，不重复相加）。系统包仅 Verilator 5.032；仓库说明 class 建议 5.054+。不将 project_ir_formal、generic_scenario_formal 的静态运行计为 class 仿真，不将功能类对照计为商用签核。
- Icarus 12.0 实测启用。覆盖真实纯 SV、参数矩阵、固定点、故障实验和 ON02 已有表格检查；table_check_ui 记录基线，ON02 封闭仍需 ON01、UX04 和集成复验。ai_privacy 系列仅为真实本地 loopback 测试，不使用外部模型。
- 当前 Qt 为 offscreen。QTest 对可见控件发送鼠标/键盘事件并验证结果。独立 Xvfb 启动因本地 UNIX socket 权限失败：[原始诊断](xcb-boundary.txt)。不作为真实 X11 桌面、CentOS 7/Windows 平台、混合 DPI 或现场可用性通过。
- 主需求中 V01/VA02、V02/VA01 和四周 EV06-02 尚未进入商用及人员试点，本基线不包含其签核。涉及未注册、降级或已知负例的详情保留在 inventory／原日志。

## 已执行失败

在这两套实际配置与指定的注册范围内，未发现既有失败、跳过或缺测。未注册项目单列，不计为通过。

UX00-03 验收目标为建立可复跑的测试基线与真实证据，不要求替代旧工程所有现场条件；没有更改任何 v2 负例或标准。
