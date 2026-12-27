# 主审交接记录

> 说明：当前分支 `implementation/ut-roadmap-v2` 仅维护需求文档与演进规划，不直接开发代码。下文中涉及的单项设计/测试/验收报告及原始回归日志（`evidence/`、`BUILD/` 等目录）保留在开发分支 `implementation/ut-roadmap`（`1c9f668`）。

基于 native_fine_gui 的 05fe9f5，在本地 implementation/ut-roadmap 上继续。需求表以 [spec.psv](spec.psv) 的原编号为准。[状态索引](README.md) 汇总所有需求状态，状态只由主审明确登记，不能通过目录存在或子智能体自报推断。

## 证据与处置

|范围|主审结论|证据|
|---|---|---|
|B01、T01–T03、S01–S04|保留构建修复、隔离故障矩阵和场景编译器，复用原始验收数据|[基线](evidence/baseline.log)、[故障](evidence/fault.log)、[场景](evidence/scenario.log)|
|F01–F05|保留两态真实计分板类与四态隔离台两组证据。返工补齐三次应检、两次已检、一次缺失，原事务 19|[类台](evidence/field-class.log)、[四态与更新](FIELD/tests.md)|
|O01–O04|独立观察逐拍对照，末拍异常必须传入失败结论。未绑定时保持旧行为|[观察日志](evidence/observer.log)|
|D01–D02|selected() 同名遮蔽已消除。扩展回归再修复缺日志提示及变更后文本查看，冲突内容不参与诊断|[Qt](evidence/qt-review.log)、[返工](DEBUG/tests.md)|
|A01–A04、I01、R01–R02|复核 94 组审计输入、9 个命令错误、列表来源行、清单移交、损坏和差异|[测试](CHECKS/tests.md)|
|D06–D07|2011 项中 2010 个非完整任务全部保留；缺测不算修复|[日志](evidence/triage.log)|
|R03|相同输入与当前工程分开重跑，原运行失败和父 ID 保留|[原样复现](evidence/history-retry.log)|
|S06、S09|正式 CLI 已接入 vectors，覆盖 CSV、TXT、全位宽边界及拒绝部分发布|[向量](VECTOR/tests.md)|
|P03–P05、S10|独立握手与 FIFO 组件，39 个正常场景、43 个预期负例。已纳入 flow_contract|[握手](FLOW/tests.md)|
|I05|追加已授权共享模型在预览后被外部修改的用例。28 次故障注入均已恢复|[回写](evidence/write.log)|

## 复跑

使用 Linux、GCC 14、Qt 6、Python 3.12、pyslang、Icarus 和支持 class 的 Verilator。以下命令在仓库根目录执行。

```sh
cmake -S . -B build -G Ninja -DSVUT_GUI=ON -DSVUT_CLASS_BENCH=ON
cmake --build build -j2
QT_QPA_PLATFORM=offscreen ctest --test-dir build -j2 --output-on-failure
python3 docs/delivery/status.py --check
```

默认关闭额外的 Verilator 类台。无 Icarus、pyslang 等依赖时部分测试不会注册，应对照日志核实实际运行项目。两态仿真不用于证明 X/Z 行为。V01 需要真实授权环境，V02 需要至少五位真实设计师，当前均未通过现场验收。

## 维护

每批最多两名子智能体。按编号分配互不重叠的文件。完成后由主审检查报告和代码、复核测试，返工后再登记。修改 status.py 的批准清单后运行 `python3 docs/delivery/status.py`，不得手改自动生成的索引。

## 工程导入复核

主审新增 native/tests/import_integration.py，直接通过 CLI 生成两版中文路径工程。两个时钟都入选时没有自动指定主时钟，人工指定 clk_b 下降沿后导出、重新加载的 JSON 一致。收发两个反向 ready 分组正确。W 从 65 改到 17，旧输出改名并新增 ack_o。核对到旧 RM 的真实赋值和检查使能两行，注释中的第三处同名字符串没有进入索引。新增输出标识缺少黄金值和检查使能。比较前后两份工程文件内容都未变化。

[三项集成记录](evidence/import.log) 采用正式 svut。首轮发现 s1 分组和 split_o 跨 RM 使能的测试与较早二进制不一致。核对源码时间后重新构建，保留两处反例断言，三项均通过。无 Qt 的独立构建也运行了跨版本测试。全量日志见 [batch-regression.log](evidence/batch-regression.log)。

## 草稿试跑与时序预览复核

I06 由核心副本准备和 Studio 集成两层验证。正式配置 11、草稿 22、上次运行 33 在同一行逐列核对，写入故障不留下半成品。运行替身首次失败，在相同副本内改种子后成功。保留已保存草稿入口和未保存草稿两条路径。无 Qt 构建也已重新链接 svut。

P01 复核发现首尾逗号及纯逗号与回写器解释不一致，退回修复。新增七个输入检查，八组共 36 个采样点及主窗口导航复测通过。[专项记录](evidence/trial-timing.log) · [草稿验收](TRIAL/acceptance.md) · [时序验收](TIMING/acceptance.md) · [上批回归](evidence/44c917a-regression.log)

[63d9580 回归](evidence/63d9580-regression.log) 59 项全部通过，耗时 52.61 秒。新增 draft_trial、draft_trial_ui、timing_preview，复用并扩展 desktop。

## 场景编辑与输出拍检查复核

按[十个验收步骤](S08-F06.md)分别审核。S08 在初版基础上补充分列编辑和整行撤销。直接对 GUI 导出文件执行 Icarus 回放，25 拍中检查 13 笔，复位取消一笔。[编辑器截图](evidence/editor.png) · [集成记录](evidence/editor.log)

F06 试升级 63d9580 的 demo_alu 时，发现生成的 monitor 使用 SV 保留字 matches，退回后改为 kind_count。保留手写 require_field 配置，预览前后计分板文件内容一致，实际升级后启用 SVA 的 pyslang 编译为 0 错误和 0 警告。另针对连续自定义包首可能复用事务 ID 的情况，改用首拍 tick 和输出索引关联，no_fire 实测通过。

主审将生成类台日志交给 svut audit，七组核对结果见[审计记录](evidence/obligation-audit.log)。[静默 RM 日志](evidence/obligation-silent.log)中，两个输入各计划三个输出，条件排除一次，剩下五次全部漏检，审计为 FAIL。单独漏发一笔仅漏检一次。完全未触达的条件审计为 INCOMPLETE。可读豁免理由经 JSON 复核。另用无 Qt 构建复核静默日志，三个输出索引均正确报漏检。

[本批完整回归](evidence/batch-regression.log) 62 项通过，耗时 60.67 秒。新增 scenario_editor、editor_replay、obligation_contract。[上批回归](evidence/63d9580-regression.log) 已另存。

下一批建议按首错定位的依赖关系处理 D03 值和差异位查看、D04 事务时间轴。V01 与 V02 继续保留待现场状态。工作区没有 uvs 和 uvd 可执行文件，未将开源仿真或 GUI 替身计入现场结论。

## v2 路线图升级与分波次交接

在 `1c9f668`（43 项主审通过资产全部保留）基础上切出 `implementation/ut-roadmap-v2`，结合芯片设计师高频诉求与架构收敛评审更新 [演进规划](ROADMAP.md) 与 [需求主表](spec.psv)（76 项扩展至 92 项，待实施 47 项，待现场 2 项）：

1. **单栈收口**：新增 `B02` 正式冻结旧 Python 生成器，后续新特性仅在原生 C++20 栈推进，不再背负双栈 parity。
2. **底座与开源快跑前置**：`E01`（无 Qt 判定库）升为 P0、新增 `E06`（声明式统一工程 IR，P0）、`E04`（后端能力矩阵与开源轻量冒烟）由 P2 升为 P1，并新增 `P08`、`S13`、`D08` 明确将既有独立组件（`FLOW`、`STIM/EDITOR`、`TRIAGE`）汇流到主干生成器与 Studio。
3. **补齐芯片设计师高价值能力**：新增 `D09`（Packed Struct 与位域解码）、`D10`（Studio 内置首错微波形）、`E08`（RTL 修改监听热复测）、`P09`（CSR 控制面+数据面协同）、`P10`（SRAM/外设行为级响应桩）、`F10`（IR 自动 SVA 断言库）、`F11`（Python/MATLAB 外部脚本黄金桥接）、`S14`（手绘波形双向激励编辑）、`U05`（五大经典模块 Blueprint 引导）、`E07`（参数化配置矩阵扫描）、`C05`（RTL 代码覆盖率源码反标）。

按 [ROADMAP.md](ROADMAP.md) 的五波次排期，Wave 1 下一批优先启动 **`B02` + `E01`**，随后推进 **`E06` + `E03`** 与 **`P08` + `S13` + `D08`** 主干汇流，再进入 Wave 2 极速调试闭环并尽早触发 `V01` / `V02` 现场试点。

