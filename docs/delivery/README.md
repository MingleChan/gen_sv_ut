# 芯片 UT 工具需求与验收进度

**Studio v3 易用性改版**　[执行提示词](v3/ARCHITECT_PROMPT.md) · [规划与验收标准](v3/PLAN.md) · [21 个实施包](v3/requirements.psv) · [43 条验收用例](v3/acceptance.psv) · [入口迁移](v3/routes.psv) · [92 项追踪](v3/trace92.psv)

本分支保留[空白进度模板](v3/progress.psv)。在[交付分支 implementation/ut-delivery-v3](https://github.com/MingleChan/gen_sv_ut/tree/implementation/ut-delivery-v3/docs/delivery/v3)执行校验脚本并登记证据。以下历史状态属于 v2，和 v3 的 43 条新验收用例分开统计。

共 92 项，主审通过 43 项，实施中 0 项，待现场 2 项，待实施 47 项。

[可执行交付计划](DELIVERY_PLAN.md) · [演进规划](ROADMAP.md) · [逐项规格与判据](spec.psv) · [审稿意见](ROADMAP_REVIEW.md)

本分支为纯需求与演进规划定稿维护分支（不直接开发代码）。既有 43 项已验收交付包与回归证据固定保留在开发分支 `implementation/ut-roadmap`（`1c9f668`）。FLOW 待 P08 并入主干，TRIAGE 待 D08 接入 Studio，商用仿真和设计师试点分别记入 V01、V02。

|编号|级别|波次|能力|依赖|状态|交付物|
|---|---|---|---|---|---|---|
|B01|P0|已验收|原生构建修复|—|通过|[开发分支 BUILD](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/BUILD)|
|B02|P0|Wave 1|单栈收口与旧生成器冻结|B01|待实施|—|
|T01|P0|已验收|独立流水线判定|B01|通过|[开发分支 FAULT](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FAULT)|
|T02|P0|已验收|隔离故障注入|T01|通过|[开发分支 FAULT](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FAULT)|
|T03|P0|已验收|故障清单和退出码|T02|通过|[开发分支 FAULT](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FAULT)|
|F01|P0|已验收|声明必检输出|B01|通过|[开发分支 FIELD](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FIELD)|
|F02|P0|已验收|逐字段计数|F01|通过|[开发分支 FIELD](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FIELD)|
|F03|P0|已验收|部分漏检阻断通过|F02|通过|[开发分支 FIELD](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FIELD)|
|F04|P0|已验收|四态未知值检查|F02|通过|[开发分支 FIELD](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FIELD)|
|F05|P0|已验收|计分板首错事件|F02|通过|[开发分支 FIELD](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FIELD)|
|O01|P0|已验收|绑定物理输出有效信号|B01|通过|[开发分支 OBS](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/OBS)|
|O02|P0|已验收|空拍多发和到期漏发|O01|通过|[开发分支 OBS](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/OBS)|
|O03|P0|已验收|未知和复位边界|O02|通过|[开发分支 OBS](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/OBS)|
|O04|P0|已验收|末拍错误传播|O02 F05|通过|[开发分支 OBS](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/OBS)|
|A01|P0|已验收|解析字段与首错|B01|通过|[开发分支 CHECKS](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/CHECKS)|
|A02|P0|已验收|识别证据缺失|A01|通过|[开发分支 CHECKS](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/CHECKS)|
|A03|P0|已验收|检查完整性结论|A02|通过|[开发分支 CHECKS](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/CHECKS)|
|A04|P0|已验收|CLI 与 CI 导出|A03|通过|[开发分支 CHECKS](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/CHECKS)|
|D01|P0|已验收|桌面首错定位|A01 F05|通过|[开发分支 DEBUG](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/DEBUG)|
|D02|P0|已验收|历史失败上下文|D01|通过|[开发分支 DEBUG](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/DEBUG)|
|S01|P1|已验收|任意位宽边界向量|B01|通过|[开发分支 STIM](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/STIM)|
|S02|P1|已验收|逐拍场景编译|S01|通过|[开发分支 STIM](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/STIM)|
|S03|P1|已验收|输出回放向量|S02|通过|[开发分支 STIM](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/STIM)|
|S04|P1|已验收|示例 RTL 回放|S03 T01|通过|[开发分支 STIM](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/STIM)|
|R01|P0|已验收|生成可移交清单|B01|通过|[开发分支 CHECKS](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/CHECKS)|
|R02|P0|已验收|复现前差异校验|R01|通过|[开发分支 CHECKS](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/CHECKS)|
|R03|P0|已验收|原样重跑与当前重跑|R02|通过|[开发分支 REPLAY](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/REPLAY)|
|R04|P1|Wave 4|失败序列缩减|S13 R02 R03 E01|待实施|—|
|I01|P0|已验收|导入工程依赖|B01|通过|[开发分支 CHECKS](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/CHECKS)|
|I02|P0|已验收|时钟复位确认|I01|通过|[开发分支 BIND](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/BIND)|
|I03|P1|已验收|信号用途分组|I01|通过|[开发分支 BIND](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/BIND)|
|I04|P0|已验收|变更影响索引|I01|通过|[开发分支 IMPACT](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/IMPACT)|
|I05|P0|已验收|回写冲突防护|I04|通过|[开发分支 WRITE](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/WRITE)|
|I06|P1|已验收|草稿试跑|I05 R01|通过|[开发分支 TRIAL](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/TRIAL)|
|P01|P1|已验收|时序配置预览|I02|通过|[开发分支 TIMING](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/TIMING)|
|P02|P1|Wave 3|拖动输出延迟|P01 E06 I05|待实施|—|
|P03|P1|已验收|弹性握手驱动|O01|通过|[开发分支 FLOW](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FLOW)|
|P04|P1|已验收|动态输出匹配|P03|通过|[开发分支 FLOW](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FLOW)|
|P05|P1|已验收|复位和清空策略|P04|通过|[开发分支 FLOW](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FLOW)|
|P06|P2|Wave 5|按 ID 乱序匹配|P04 P08|待实施|—|
|P07|P2|Wave 5|多时钟观察|P05 P08 E06|待实施|—|
|P08|P1|Wave 1|弹性握手协议并入主干生成器|E06 E01 F06 P03 P04 P05|待实施|—|
|P09|P1|Wave 3|控制面 CSR 与数据面双通道协同|E06 P08|待实施|—|
|P10|P1|Wave 3|常用外设行为级响应桩库|E06 P08|待实施|—|
|S05|P1|Wave 3|握手场景事件|S13 P08|待实施|—|
|S06|P1|已验收|向量文件导入|S03|通过|[开发分支 VECTOR](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/VECTOR)|
|S07|P1|Wave 3|并行场景调度|S05|待实施|—|
|S08|P1|已验收|场景可视编辑|S03|通过|[开发分支 EDITOR](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/EDITOR)|
|S09|P1|已验收|算术边界模板|S01|通过|[开发分支 VECTOR](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/VECTOR)|
|S10|P1|已验收|FIFO 边界模板|P03|通过|[开发分支 FLOW](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FLOW)|
|S11|P2|Wave 5|寄存器行为模板|P09|待实施|—|
|S12|P2|Wave 5|突发边界模板|P06|待实施|—|
|S13|P1|Wave 1|通用 DUT 场景绑定与正式 TB 集成|E06 I03 S03 S06 S08|待实施|—|
|S14|P1|Wave 3|手绘波形双向激励编辑|S13 U03 S05|待实施|—|
|F06|P1|已验收|输出拍和条件义务|F02 O02|通过|[开发分支 OBLIGATION](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/OBLIGATION)|
|F07|P1|Wave 3|定点黄金计算|F04|待实施|—|
|F08|P1|Wave 3|离线黄金向量|S13 F06 P08|待实施|—|
|F09|P2|Wave 5|C++ 模型适配|F07 E04 E06|待实施|—|
|F10|P1|Wave 3|IR 驱动的内置协议与复位 SVA 库|E06 P08 E04 E01 F06|待实施|—|
|F11|P1|Wave 3|外部脚本黄金模型桥接|E06 F08 R02|待实施|—|
|D03|P1|Wave 2|值和差异位查看|D01 E01 E03|待实施|—|
|D04|P1|Wave 2|事务时间轴|D01 P01 E01 E03 P08|待实施|—|
|D05|P1|Wave 2|波形跳时与降级|D04 R02 E04|待实施|—|
|D06|P1|已验收|回归失败聚类|A04|通过|[开发分支 TRIAGE](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/TRIAGE)|
|D07|P1|已验收|可比历史差异|D06 R01|通过|[开发分支 TRIAGE](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/TRIAGE)|
|D08|P1|Wave 1|回归聚类与历史差异接入 Studio|E01 E03 R03 D06 D07|待实施|—|
|D09|P1|Wave 2|Packed Struct 与自定义位域解码|D03 E06|待实施|—|
|D10|P1|Wave 2|Studio 内置轻量微波形视图|D04 E03|待实施|—|
|C01|P1|Wave 4|激励分布漏斗|S05|待实施|—|
|C02|P1|Wave 4|场景覆盖点|F06 S05|待实施|—|
|C03|P1|Wave 4|缺口定向用例|C02 S13|待实施|—|
|C04|P1|Wave 4|可合并回归摘要|C02 D07 E07|待实施|—|
|C05|P1|Wave 4|RTL 代码覆盖率源码反标视图|E04 I01 E06|待实施|—|
|U01|P1|Wave 2|任务工作区和选择保持|D01 E01|待实施|—|
|U02|P1|Wave 4|窄屏与缩放|U01|待实施|—|
|U03|P1|Wave 3|表格批量编辑|S13|待实施|—|
|U04|P1|Wave 2|全局可信度与运行来源 HUD|I06 R02 E01 E06|待实施|—|
|U05|P1|Wave 3|五大经典芯片模块 Blueprint 引导|P08 P09 P10 S13 E04 U01 U04|待实施|—|
|E01|P0|Wave 1|无 Qt 判定库|A03 D01|待实施|—|
|E02|P1|Wave 2|编译缓存解释|R01 E06|待实施|—|
|E03|P1|Wave 1|有界事件存储|A01 E01|待实施|—|
|E04|P1|Wave 2|仿真后端能力声明与开源快跑闭环|E01 E06|待实施|—|
|E05|P1|Wave 4|团队失败证据包|R02 A04 E01 E06 R03|待实施|—|
|E06|P0|Wave 1|声明式统一验证工程 IR|B02 I01 I02 I03 I05|待实施|—|
|E07|P1|Wave 4|参数化配置矩阵扫描|E06 E02 E04 R02|待实施|—|
|E08|P1|Wave 2|RTL 修改感知与秒级热复测|E02 R03 E01 U04|待实施|—|
|M01|P2|Wave 5|离线隐私配置|E05|待实施|—|
|M02|P2|Wave 5|引用式诊断|M01 D04|待实施|—|
|M03|P2|Wave 5|测试与断言草稿|M01 S09 F10 I05|待实施|—|
|M04|P2|Wave 5|覆盖缺口建议|M02 C03|待实施|—|
|V01|P0|Wave 2|真实工具交叉验收|F05 O04 A04|待现场|—|
|V02|P1|Wave 2|设计师可用性试点|D05 D10 R03 U04|待现场|—|
