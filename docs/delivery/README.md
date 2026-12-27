# 芯片 UT 工具需求与验收进度

共 76 项，主审通过 43 项，实施中 0 项，待现场 2 项，待实施 31 项。

[逐项输入规格和验收判据](spec.psv) · [主审记录](REVIEW.md) · [全量回归](evidence/batch-regression.log)

通过范围以单项验收报告为准。FLOW 为独立 SV 组件，TRIAGE 为 CLI。商用仿真和设计师试点分别记入 V01、V02。

|编号|级别|能力|依赖|状态|交付物|
|---|---|---|---|---|---|
|B01|P0|原生构建修复|—|通过|[设计](BUILD/design.md) · [测试](BUILD/tests.md) · [验收](BUILD/acceptance.md)|
|T01|P0|独立流水线判定|B01|通过|[设计](FAULT/design.md) · [测试](FAULT/tests.md) · [验收](FAULT/acceptance.md)|
|T02|P0|隔离故障注入|T01|通过|[设计](FAULT/design.md) · [测试](FAULT/tests.md) · [验收](FAULT/acceptance.md)|
|T03|P0|故障清单和退出码|T02|通过|[设计](FAULT/design.md) · [测试](FAULT/tests.md) · [验收](FAULT/acceptance.md)|
|F01|P0|声明必检输出|B01|通过|[设计](FIELD/design.md) · [测试](FIELD/tests.md) · [验收](FIELD/acceptance.md)|
|F02|P0|逐字段计数|F01|通过|[设计](FIELD/design.md) · [测试](FIELD/tests.md) · [验收](FIELD/acceptance.md)|
|F03|P0|部分漏检阻断通过|F02|通过|[设计](FIELD/design.md) · [测试](FIELD/tests.md) · [验收](FIELD/acceptance.md)|
|F04|P0|四态未知值检查|F02|通过|[设计](FIELD/design.md) · [测试](FIELD/tests.md) · [验收](FIELD/acceptance.md)|
|F05|P0|计分板首错事件|F02|通过|[设计](FIELD/design.md) · [测试](FIELD/tests.md) · [验收](FIELD/acceptance.md)|
|O01|P0|绑定物理输出有效信号|B01|通过|[设计](OBS/design.md) · [测试](OBS/tests.md) · [验收](OBS/acceptance.md)|
|O02|P0|空拍多发和到期漏发|O01|通过|[设计](OBS/design.md) · [测试](OBS/tests.md) · [验收](OBS/acceptance.md)|
|O03|P0|未知和复位边界|O02|通过|[设计](OBS/design.md) · [测试](OBS/tests.md) · [验收](OBS/acceptance.md)|
|O04|P0|末拍错误传播|O02 F05|通过|[设计](OBS/design.md) · [测试](OBS/tests.md) · [验收](OBS/acceptance.md)|
|A01|P0|解析字段与首错|B01|通过|[设计](CHECKS/design.md) · [测试](CHECKS/tests.md) · [验收](CHECKS/acceptance.md)|
|A02|P0|识别证据缺失|A01|通过|[设计](CHECKS/design.md) · [测试](CHECKS/tests.md) · [验收](CHECKS/acceptance.md)|
|A03|P0|检查完整性结论|A02|通过|[设计](CHECKS/design.md) · [测试](CHECKS/tests.md) · [验收](CHECKS/acceptance.md)|
|A04|P0|CLI 与 CI 导出|A03|通过|[设计](CHECKS/design.md) · [测试](CHECKS/tests.md) · [验收](CHECKS/acceptance.md)|
|D01|P0|桌面首错定位|A01 F05|通过|[设计](DEBUG/design.md) · [测试](DEBUG/tests.md) · [验收](DEBUG/acceptance.md)|
|D02|P0|历史失败上下文|D01|通过|[设计](DEBUG/design.md) · [测试](DEBUG/tests.md) · [验收](DEBUG/acceptance.md)|
|S01|P1|任意位宽边界向量|B01|通过|[设计](STIM/design.md) · [测试](STIM/tests.md) · [验收](STIM/acceptance.md)|
|S02|P1|逐拍场景编译|S01|通过|[设计](STIM/design.md) · [测试](STIM/tests.md) · [验收](STIM/acceptance.md)|
|S03|P1|输出回放向量|S02|通过|[设计](STIM/design.md) · [测试](STIM/tests.md) · [验收](STIM/acceptance.md)|
|S04|P1|示例 RTL 回放|S03 T01|通过|[设计](STIM/design.md) · [测试](STIM/tests.md) · [验收](STIM/acceptance.md)|
|R01|P0|生成可移交清单|B01|通过|[设计](CHECKS/design.md) · [测试](CHECKS/tests.md) · [验收](CHECKS/acceptance.md)|
|R02|P0|复现前差异校验|R01|通过|[设计](CHECKS/design.md) · [测试](CHECKS/tests.md) · [验收](CHECKS/acceptance.md)|
|R03|P0|原样重跑与当前重跑|R02|通过|[设计](REPLAY/design.md) · [测试](REPLAY/tests.md) · [验收](REPLAY/acceptance.md)|
|R04|P1|失败序列缩减|S04 R02|待实施|—|
|I01|P0|导入工程依赖|B01|通过|[设计](CHECKS/design.md) · [测试](CHECKS/tests.md) · [验收](CHECKS/acceptance.md)|
|I02|P0|时钟复位确认|I01|通过|[设计](BIND/design.md) · [测试](BIND/tests.md) · [验收](BIND/acceptance.md)|
|I03|P1|信号用途分组|I01|通过|[设计](BIND/design.md) · [测试](BIND/tests.md) · [验收](BIND/acceptance.md)|
|I04|P0|变更影响索引|I01|通过|[设计](IMPACT/design.md) · [测试](IMPACT/tests.md) · [验收](IMPACT/acceptance.md)|
|I05|P0|回写冲突防护|I04|通过|[设计](WRITE/design.md) · [测试](WRITE/tests.md) · [验收](WRITE/acceptance.md)|
|I06|P1|草稿试跑|I05 R01|通过|[设计](TRIAL/design.md) · [测试](TRIAL/tests.md) · [验收](TRIAL/acceptance.md)|
|P01|P1|时序配置预览|I02|通过|[设计](TIMING/design.md) · [测试](TIMING/tests.md) · [验收](TIMING/acceptance.md)|
|P02|P1|拖动输出延迟|P01|待实施|—|
|P03|P1|弹性握手驱动|O01|通过|[设计](FLOW/design.md) · [测试](FLOW/tests.md) · [验收](FLOW/acceptance.md)|
|P04|P1|动态输出匹配|P03|通过|[设计](FLOW/design.md) · [测试](FLOW/tests.md) · [验收](FLOW/acceptance.md)|
|P05|P1|复位和清空策略|P04|通过|[设计](FLOW/design.md) · [测试](FLOW/tests.md) · [验收](FLOW/acceptance.md)|
|P06|P2|按 ID 乱序匹配|P04|待实施|—|
|P07|P2|多时钟观察|P05|待实施|—|
|S05|P1|握手场景事件|S02 P03|待实施|—|
|S06|P1|向量文件导入|S03|通过|[设计](VECTOR/design.md) · [测试](VECTOR/tests.md) · [验收](VECTOR/acceptance.md)|
|S07|P1|并行场景调度|S05|待实施|—|
|S08|P1|场景可视编辑|S03|通过|[设计](EDITOR/design.md) · [测试](EDITOR/tests.md) · [验收](EDITOR/acceptance.md)|
|S09|P1|算术边界模板|S01|通过|[设计](VECTOR/design.md) · [测试](VECTOR/tests.md) · [验收](VECTOR/acceptance.md)|
|S10|P1|FIFO 边界模板|P03|通过|[设计](FLOW/design.md) · [测试](FLOW/tests.md) · [验收](FLOW/acceptance.md)|
|S11|P2|寄存器行为模板|P03|待实施|—|
|S12|P2|突发边界模板|P06|待实施|—|
|F06|P1|输出拍和条件义务|F02 O02|通过|[设计](OBLIGATION/design.md) · [测试](OBLIGATION/tests.md) · [验收](OBLIGATION/acceptance.md)|
|F07|P1|定点黄金计算|F04|待实施|—|
|F08|P1|离线黄金向量|S06 F06|待实施|—|
|F09|P2|C++ 模型适配|F07|待实施|—|
|D03|P1|值和差异位查看|D01|待实施|—|
|D04|P1|事务时间轴|D01 P01|待实施|—|
|D05|P1|波形跳时与降级|D04 R02|待实施|—|
|D06|P1|回归失败聚类|A04|通过|[设计](TRIAGE/design.md) · [测试](TRIAGE/tests.md) · [验收](TRIAGE/acceptance.md)|
|D07|P1|可比历史差异|D06 R01|通过|[设计](TRIAGE/design.md) · [测试](TRIAGE/tests.md) · [验收](TRIAGE/acceptance.md)|
|C01|P1|激励分布漏斗|S05|待实施|—|
|C02|P1|场景覆盖点|F06|待实施|—|
|C03|P1|缺口定向用例|C02 S08|待实施|—|
|C04|P1|可合并回归摘要|C02 D07|待实施|—|
|U01|P1|任务工作区和选择保持|D01|待实施|—|
|U02|P1|窄屏与缩放|U01|待实施|—|
|U03|P1|表格批量编辑|S08|待实施|—|
|U04|P1|运行来源提示|I06 R02|待实施|—|
|E01|P1|无 Qt 判定库|A03 D01|待实施|—|
|E02|P1|编译缓存解释|R01|待实施|—|
|E03|P1|有界事件存储|A01|待实施|—|
|E04|P2|仿真后端能力声明|E01|待实施|—|
|E05|P1|团队失败证据包|R02 A04|待实施|—|
|M01|P2|离线隐私配置|E05|待实施|—|
|M02|P2|引用式诊断|M01 D04|待实施|—|
|M03|P2|测试与断言草稿|M01 S09|待实施|—|
|M04|P2|覆盖缺口建议|M02 C03|待实施|—|
|V01|P0|真实工具交叉验收|F05 O04 A04|待现场|—|
|V02|P1|设计师可用性试点|D05 R03|待现场|—|
