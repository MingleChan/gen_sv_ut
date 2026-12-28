# 主审交接记录

> 说明：当前分支 `implementation/ut-roadmap-v2` 仅维护需求文档、技术契约与演进规划，不直接开发代码。下文中引用的既有 43 项设计/测试/验收报告及原始回归日志均固定指向开发分支 `implementation/ut-roadmap` 的提交 `1c9f668`，构建与回归命令均在开发分支执行。

基于 `native_fine_gui` 的 `05fe9f5`，在开发分支 `implementation/ut-roadmap` 完成首批 43 项交付；随后切出规划分支 `implementation/ut-roadmap-v2` 完成全量升级与审稿定稿。需求表以 [spec.psv](spec.psv) 的唯一实施 ID 为准。[状态索引](README.md) 汇总所有需求状态，状态只由主审明确登记，不能通过目录存在或子智能体自报推断。

## 证据与处置（`implementation/ut-roadmap` · `1c9f668` 留存）

|范围|主审结论|开发分支证据（`1c9f668`）|
|---|---|---|
|B01、T01–T03、S01–S04|保留构建修复、隔离故障矩阵和场景编译器，复用原始验收数据|[基线](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/baseline.log)、[故障](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/fault.log)、[场景](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/scenario.log)|
|F01–F05|保留两态真实计分板类与四态隔离台两组证据。返工补齐三次应检、两次已检、一次缺失，原事务 19|[类台](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/field-class.log)、[四态与更新](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FIELD/tests.md)|
|O01–O04|独立观察逐拍对照，末拍异常必须传入失败结论。未绑定时保持旧行为|[观察日志](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/observer.log)|
|D01–D02|selected() 同名遮蔽已消除。扩展回归再修复缺日志提示及变更后文本查看，冲突内容不参与诊断|[Qt](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/qt-review.log)、[返工](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/DEBUG/tests.md)|
|A01–A04、I01、R01–R02|初版复核 94 组审计输入（F06 阶段已扩至 117 组）、9 个命令错误、列表来源行、清单移交、损坏和差异|[测试](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/CHECKS/tests.md)|
|D06–D07|2011 项中 2010 个非完整任务全部保留；缺测不算修复|[日志](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/triage.log)|
|R03|相同输入与当前工程分开重跑，原运行失败和父 ID 保留|[原样复现](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/history-retry.log)|
|S06、S09|正式 CLI 已接入 vectors，覆盖 CSV、TXT、全位宽边界及拒绝部分发布|[向量](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/VECTOR/tests.md)|
|P03–P05、S10|独立握手与 FIFO 组件，39 个正常场景、43 个预期负例。已纳入 flow_contract|[握手](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FLOW/tests.md)|
|I05|追加已授权共享模型在预览后被外部修改的用例。28 次故障注入均已恢复|[回写](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/write.log)|

## 复跑（在开发分支执行）

使用 Linux、GCC 14、Qt 6、Python 3.12、pyslang、Icarus 和支持 class 的 Verilator。以下命令在开发分支（`implementation/ut-roadmap`）仓库根目录执行：

```sh
cmake -S . -B build -G Ninja -DSVUT_GUI=ON -DSVUT_CLASS_BENCH=ON
cmake --build build -j2
QT_QPA_PLATFORM=offscreen ctest --test-dir build -j2 --output-on-failure
python3 docs/delivery/status.py --check --mode dev
```

在纯规划分支（`implementation/ut-roadmap-v2`）仅执行文档校验：

```sh
python3 docs/delivery/status.py --check --mode docs
```

默认关闭额外的 Verilator 类台。无 Icarus、pyslang 等依赖时部分测试不会注册，应对照日志核实实际运行项目。两态仿真不用于证明 X/Z 行为。V01 需要真实授权环境，V02 需要至少五位真实设计师，当前均未通过现场验收。

## 维护

每批最多两名子智能体。按编号分配互不重叠的文件。完成后由主审检查报告和代码、复核测试，返工后再登记。修改 `status.py` 的批准清单或 `spec.psv` 后必须运行 `python3 docs/delivery/status.py`（显式指定 `--mode docs` 或 `--mode dev`），不得手改自动生成的索引。

## 历史批次复核记录（`implementation/ut-roadmap` · `1c9f668` 留存）

### 工程导入复核

主审新增 `native/tests/import_integration.py`，直接通过 CLI 生成两版中文路径工程。两个时钟都入选时没有自动指定主时钟，人工指定 `clk_b` 下降沿后导出、重新加载的 JSON 一致。收发两个反向 ready 分组正确。W 从 65 改到 17，旧输出改名并新增 `ack_o`。核对到旧 RM 的真实赋值和检查使能两行，注释中的第三处同名字符串没有进入索引。新增输出标识缺少黄金值和检查使能。比较前后两份工程文件内容都未变化。

[三项集成记录](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/import.log) 采用正式 svut。首轮发现 s1 分组和 split_o 跨 RM 使能的测试与较早二进制不一致。核对源码时间后重新构建，保留两处反例断言，三项均通过。无 Qt 的独立构建也运行了跨版本测试。全量日志见 [batch-regression.log](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/batch-regression.log)。

### 草稿试跑与时序预览复核

I06 由核心副本准备和 Studio 集成两层验证。正式配置 11、草稿 22、上次运行 33 在同一行逐列核对，写入故障不留下半成品。运行替身首次失败，在相同副本内改种子后成功。保留已保存草稿入口和未保存草稿两条路径。无 Qt 构建也已重新链接 svut。

P01 复核发现首尾逗号及纯逗号与回写器解释不一致，退回修复。新增七个输入检查，八组共 36 个采样点及主窗口导航复测通过。[专项记录](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/trial-timing.log) · [草稿验收](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/TRIAL/acceptance.md) · [时序验收](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/TIMING/acceptance.md) · [上批回归](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/44c917a-regression.log)

[63d9580 回归](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/63d9580-regression.log) 59 项全部通过，耗时 52.61 秒。新增 `draft_trial`、`draft_trial_ui`、`timing_preview`，复用并扩展 `desktop`。

### 场景编辑与输出拍检查复核

按[十个验收步骤](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/S08-F06.md)分别审核。S08 在初版基础上补充分列编辑和整行撤销。直接对 GUI 导出文件执行 Icarus 回放，25 拍中检查 13 笔，复位取消一笔。[编辑器截图](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/editor.png) · [集成记录](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/editor.log)

F06 试升级 `63d9580` 的 `demo_alu` 时，发现生成的 monitor 使用 SV 保留字 `matches`，退回后改为 `kind_count`。保留手写 `require_field` 配置，预览前后计分板文件内容一致，实际升级后启用 SVA 的 pyslang 编译为 0 错误和 0 警告。另针对连续自定义包首可能复用事务 ID 的情况，改用首拍 tick 和输出索引关联，`no_fire` 实测通过。

主审将生成类台日志交给 `svut audit`，七组核对结果见[审计记录](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/obligation-audit.log)。[静默 RM 日志](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/obligation-silent.log)中，两个输入各计划三个输出，条件排除一次，剩下五次全部漏检，审计为 FAIL。单独漏发一笔仅漏检一次。完全未触达的条件审计为 INCOMPLETE。可读豁免理由经 JSON 复核。另用无 Qt 构建复核静默日志，三个输出索引均正确报漏检。至此独立 CLI 审计回归由初版 94 组扩展至 117 组输入与 9 组命令错误。

[本批完整回归](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/batch-regression.log) 62 项通过，耗时 60.67 秒。新增 `scenario_editor`、`editor_replay`、`obligation_contract`。[上批回归](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/63d9580-regression.log) 已另存。

> 历史排期注记（`1c9f668` 阶段，已被下方 v2 定稿排期替代）：原 v1 阶段曾建议先做 D03/D04。V01 与 V02 继续保留待现场状态，工作区无 uvs/uvd 可执行文件，未将开源仿真或 GUI 替身计入现场结论。

## v2 路线图审稿采纳与定稿交接

在 `1c9f668`（43 项主审通过资产全部冻结保留）基础上切出 `implementation/ut-roadmap-v2`，完成全量规划升级并全盘采纳 [ROADMAP_REVIEW.md](ROADMAP_REVIEW.md)（`cf29fb0`）审稿意见，形成最终定稿交付体系：

1. **核心交付件**：[DELIVERY_PLAN.md](DELIVERY_PLAN.md)（五大实施前契约 + 17 批次排期 + 49 项分解清单 + 量化 KPI）、[ROADMAP.md](ROADMAP.md)（v2 定稿总览）、[spec.psv](spec.psv)（92 项完整规格与全部 26 条增补硬依赖）、[status.py](status.py)（显式模式与全维度校验）与 [README.md](README.md)。
2. **五大前置契约已冻结**：`E01` 三维终判与 `+TC=all` 规则、`E06` `svut.project.v1` 与三层文件权属、`P08` `ordered_untagged`/`ordered_tagged` 匹配与独立义务分母、`E03` `svut.event.v2` 无损四态与有界存储、`E04` L0–L3 签核等级与五后端矩阵。
3. **现行首批执行指令**：开发分支首批立即启动 **Batch `W1.1`（`B02` 单栈收口 + `E01` 无 Qt 判定库）** 并同步预审 `E06`；随后执行 **`W1.2`（`E06` + `E03` + `E04` 兼容预研）** 与 **`W1.3`（`P08` + `S13` + `D08` 主干汇流）**，再进入 Wave 2 调试闭环并在交付前 2 个 Blueprint 后尽早启动 `V01` 首轮与 `V02` 试点。
