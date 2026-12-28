# SVUT v2 需求规划审稿意见与验收规格补充

**审稿结论为有条件通过。** 建议保留 [92 项主表](spec.psv) 的编号、既有 43 项主审结论和[五波次路线](ROADMAP.md)。优先解决统一终判、旧工程迁移、无标签握手匹配、调试数据采集、开源后端资格五个问题，再以正式生成工程验证各模块协作结果。

本稿评审 [MASTER_PLAN](MASTER_PLAN.md)、[ROADMAP](ROADMAP.md)、[spec.psv](spec.psv)、[README](README.md)、[REVIEW](REVIEW.md) 和 [status.py](status.py)。文中的建议、性能目标和候选编号供后续评审，均未写入正式主表或批准清单。交付状态仍以 [状态索引](README.md) 和各包验收报告为准。

| 基线 | 固定版本 | 用途 |
|---|---|---|
| 原始架构 | [native_fine_gui · 05fe9f5](https://github.com/MingleChan/gen_sv_ut/tree/05fe9f5d654a1f08614f8a6d9166acc720dbc231) | 核实原有能力 |
| 开发与交付 | [implementation/ut-roadmap · 1c9f668](https://github.com/MingleChan/gen_sv_ut/tree/1c9f668e2d66e1b932381e432189f4014a4151a2) | 源码、测试、旧 76 项规格和 43 项交付证据 |
| 规划 | [implementation/ut-roadmap-v2 · 2a72971](https://github.com/MingleChan/gen_sv_ut/tree/2a72971bc4e051eaa5a64a297ec0680af12ee4a5/docs/delivery) | 本次审稿对象 |

下文 `native/`、`templates/`、`examples/`、`core/` 及交付包行号均指开发基线，六个规划文件的行号指规划基线。两个分支的共同祖先为 `1c9f668`。

## 1. 核查结果与变更范围

### 1.1 主表、状态和排期

| 优先级 | 总数 | 已通过 | 待实施 | 待现场 |
|---|---:|---:|---:|---:|
| P0 | 30 | 26 | 3 | 1 |
| P1 | 53 | 17 | 35 | 1 |
| P2 | 9 | 0 | 9 | 0 |
| 合计 | 92 | 43 | 47 | 2 |

- 旧 76 个 ID 全部保留，61 行不变，15 行调整，新增 16 行。43 个已批准 ID 的七列规格均未修改，18 个交付包的批准映射一致，设计、测试、验收三类文档中均能找到相应 ID。
- 92 个 ID 唯一，无未知依赖、依赖环或已通过项依赖未通过项。按主表已登记的边检查，五波次没有跨波次倒置、漏排或重排。Wave 1–5 各有 7、10、12、9、9 项待实施，Wave 2 另触发 2 项现场任务。
- 旧项只有 E01 从 P1 提到 P0、E04 从 P2 提到 P1。下表记录 12 项依赖变化。另有 D05、U02、E01 调整内容而未修改依赖。

| ID | 旧依赖 | v2 依赖 |
|---|---|---|
| R04 | S04 R02 | S13 R02 |
| S05 | S02 P03 | S13 P08 |
| S11 | P03 | P09 |
| F08 | S06 F06 | S13 F06 |
| D04 | D01 P01 | D01 P01 E01 |
| C03 | C02 S08 | C02 S13 |
| U01 | D01 | D01 E01 |
| U03 | S08 | S13 |
| U04 | I06 R02 | I06 R02 E01 |
| E03 | A01 | A01 E01 |
| E04 | E01 | E01 E06 |
| V02 | D05 R03 | D05 D10 R03 U04 |

### 1.2 复核方法及证据限制

本次执行两版 `status.py --check`，均通过。在仓库外用 GCC 14.2、C++20 和临时测试入口编译开发版审计、回归判定和聚类实现，并复跑以下契约测试。

| 项目 | 结果 |
|---|---|
| [audit_contract.py](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/tests/audit_contract.py) | 117 组审计输入，文本、JSON、JUnit 三种输出及 9 组命令错误通过 |
| [triage_contract.py](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/tests/triage_contract.py) | 2011 个任务、6 个失败组、2010 个重试键全部保留，可比、缺测、不可比及异常输入通过 |
| [已有完整 CTest 日志](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/batch-regression.log) | 开发版留存 62/62 通过，耗时 60.67 秒 |

本次未重跑全量 CTest、完整 SV 仿真及 Qt 桌面测试。下文明确区分构造日志、独立组件、正式生成类台、抽取四态逻辑和完整现场执行。V01、V02 均保留待现场状态。

## 2. 实施前需要确定的五项契约

### 2.1 E01 统一执行结果与审计结论

[回归判定](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/sim/regress.cpp#L75-L113)检查进程状态、PASS 标志和失败关键字，[审计器](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/sim/audit.cpp#L211-L317)检查必检字段、输出义务、尾标和终态，[桌面任务状态机](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/gui/run_summary.cpp#L164-L290)另外处理进程、中断及消息归并。[HTML 报告](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/sim/report.cpp#L229-L263)也有独立扫描路径。单纯把这些函数移到同一个库，仍会保留不同的通过语义。

**实测反例。** 用 `audit_contract.py:9–16` 的 `field`、`end`、`ok`、`skip` 构造日志，进程返回码设为 0，采用 [Makefile 默认 FAIL_PATTERN](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/templates/sim/Makefile.tpl#L29)，分别调用 `regress.cpp` 中的 `verdict` 和 `svut::audit::read`。

| 输入，按行排列 | 回归 | 审计 |
|---|---|---|
| field、end、ok | PASS | COMPLETE |
| 只有 ok | PASS | UNVERIFIED |
| field、ok，缺尾标 | PASS | UNVERIFIED |
| skip、end、ok，漏检一次 | PASS | INCOMPLETE |
| field 中 UNKNOWN=1、end、ok | PASS | FAIL |
| 正常三行前加 `[FLOW_ISSUE] KIND=GAP CYCLE=2 EPOCH=0 SEQ=1` | PASS | COMPLETE |
| 正常三行后加 `[SVA][a_no_xz_result] bad` | PASS | COMPLETE |
| [F06 静默 RM 实际留存日志](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/obligation-silent.log) | FAIL | FAIL |

FLOW 和 SVA 两行是兼容性探针，证明孤立文本没有进入现有判定协议。正式 TB 已通过 `g_sva_err_cnt` 传播断言错误，以上探针不能证明完整 TB 的 SVA 必然漏报。正式接入时应让生产者输出可验证的结构化结果，并检查最终汇总与失败事件一致。

建议将结果分为三个维度，工程是否过期另存。

| 维度 | 建议值 | 用途 |
|---|---|---|
| execution | NOT_STARTED、RUNNING、SUCCESS、FAILED、TIMEOUT、CANCELLED、TOOL_ERROR | 进程和任务生命周期 |
| audit | COMPLETE、INCOMPLETE、FAIL、UNVERIFIED、INVALID | 延续 A01–A04 的证据语义 |
| qualification | FULL、LIMITED、UNSUPPORTED | 相对本次请求的能力范围 |

正式通过要求执行成功、审计 COMPLETE、声明能力全部满足、输入与当前工程一致。二态冒烟可在指定的冒烟任务中通过，不能计入四态签核。过期仅影响当前适用性，历史原始结果必须保留。

**验收补充**

1. CLI、Studio、CI、HTML 使用同一结构。整文件、逐行、单字节分块输入得到相同结果。A04 保持 COMPLETE 返回 0、未通过返回 1、参数错误返回 2。
2. 对上述全部反例和既有 117 组样本做表驱动回归。验证非零退出伴随 PASS、超时、取消、迟到失败、双终态、日志截断和进程启动失败。
3. 归并由 SCB、OBS、FLOW、SVA 产生的事件。保留每个来源的证据和确定的首因顺序，不能用后到的成功消息覆盖失败。
4. [dut_test_mgr](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/templates/tb/tests/dut_test_mgr.sv.tpl#L56-L109) 支持 `+TC=all`，现有单日志审计器会拒绝重复汇总。应按测试用例分段审计再汇总父任务，或正式审计限定单 TC 单日志。缺少归属信息时明确阻断。
5. [CMakeLists.txt](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/CMakeLists.txt#L13-L58) 已把 audit 和 inputs 放入 `svut_core`。保留已有实现，优先抽离 Qt 的 RunLedger 业务规则及 CLI 回归归并逻辑。建议 `svut_core` 负责工程、生成与场景，`svut_sim` 负责任务、后端、缓存、审计和聚类。独立构建不得链接 Qt。

### 2.2 E06 工程 IR、所有权与无损迁移

[旧 schema](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/core/workbench/schema.cpp#L19-L35)、[同步逻辑](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/core/workbench/sync.cpp#L154-L193)和[分组工程](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/core/workbench/graph.cpp#L45-L75)表明，只有 `ut_gui_config.json` 无法描述完整工程。需要联合读取 `.ut-state.json`、旧配置 v4、分组布局 v5、用户区、绑定报告、协议、SCB 义务、谓词、共享 RM、filelist、Makefile 和草稿。历史运行快照作为只读证据继续保留。

**建议 IR 只对工具管理的声明式配置拥有写入权。** 手写 SV 和模型保留原文件。无法反解的逻辑登记为不透明引用，说明无法分析的范围。避免把无法识别的用户逻辑重写为默认值。

```json
{
  "schema": "svut.project.v1",
  "project_id": "...",
  "dut": {},
  "sources": [],
  "parameters": {},
  "parameter_sets": [],
  "clock_domains": [],
  "resets": [],
  "ports": [],
  "channels": [],
  "instructions": [],
  "scenarios": [],
  "models": [],
  "obligations": [],
  "assertions": [],
  "coverage": [],
  "backends": [],
  "ownership": {},
  "extensions": {}
}
```

| 对象归属 | 更新规则 |
|---|---|
| managed | 根据 IR 生成，提交前核实预览版本 |
| user_owned | 受保护区、手写谓词、共享 RM 保持原始内容，冲突明确确认 |
| external | 保存引用、接口、版本和摘要，默认禁止覆盖 |

- 将 GUI 临时选择、运行证据和编译缓存从声明式配置分离。类型与宽度求值区分 RESOLVED、SYMBOLIC、UNRESOLVED、UNSUPPORTED。未知宽度不得隐式按一位生成。
- `graph.cpp:74–75` 中 legacy 身份含工程路径。首次成功迁移后固化稳定 ID，移动目录后保持指令、用例、模型、覆盖点和检查规则的引用关系。
- 拒绝未知主版本、重复 JSON 键、重复 ID、悬空引用、冲突绑定、越界掩码及非法字段。错误定位到文件和 JSON 路径。可保留的扩展字段必须往返不丢失。
- 迁移顺序为识别布局、构建候选 IR、验证语义、展示差异、在副本生成与核对、确认提交、再次迁移确认无变化。写入前再次核验原文件，冲突和故障不得留下半迁移工程。

| 分步验收 | 样本与判据 |
|---|---|
| E06.1 Schema | 端口、类型、版本、稳定 ID、错误定位及 CLI/Studio 语义等价 |
| E06.2 迁移 | 无配置、v4、v5、已保存和未保存草稿、外部修改、共享 RM、手写 F01/F06 和 predicate |
| E06.3 生成 | 固定延迟、多输出拍、下降沿、低有效复位、未知类型拒绝，用户区保持完整 |
| E06.4 回写 | 中文空格路径、CRLF、预览后篡改、故障回滚、二次执行无差异、旧备份可恢复 |
| E06.5 身份 | 整体移目录、参数变化、模型变更、未来版本和扩展字段，失效与兼容策略可解释 |

### 2.3 P08 弹性握手与独立义务

现有 [rv_checker](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/examples/ready_valid/rv_checker.sv#L1-L20) 要求响应回传 `rsp_epoch` 与 `rsp_seq`。普通无标签 DUT 仅有 valid、ready 和 payload。连续相同数据时，某些丢失、重发、旧代响应无法由数据唯一识别。把检查器自己生成的队首标签附回响应，会掩盖这种不可判定性。

| 匹配模式 | 支持范围 |
|---|---|
| ordered_untagged | 顺序、数量、数据、稳定性和超时。身份不足时说明无法确定的原因 |
| ordered_tagged | 回传可信标签时追加 GAP、REPLAY、STALE 和身份检查 |
| id_ordered | 预留多 ID 有序子队列，由 P06 验收 |

[正式 monitor](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/templates/tb/env/dut_monitor.sv.tpl#L197-L245) 仍按 `tick + latency` 建立到期窗口。固定延迟继续沿用原语义，弹性通道由真实 ACCEPT 独立建立 F06 应检义务。不能依赖 RM 是否投递期望来决定分母。

- 区分 OFFER、ACCEPT、AVAILABLE、COMPLETE、COMPARE、CANCEL、TIMEOUT 和 DRAIN。仅 valid 与 ready 均确定为 1 时消费。控制未知不能当成有效握手。
- 独立配置等待输入 ready、接受到首次可用、响应已有效到消费三类上限。延迟上限包含边界。首次有效后等待 ready 不再重复登记 AVAILABLE。
- 定义复位抢占、同沿 flush/kill、接受新请求与零延迟返回的处理顺序。沿用 FLOW 时先取消旧项，再接受请求，最后处理响应。已取消项不得计入已检，全部取消不得 COMPLETE。
- 显式定义队列容量、排空、重复 payload、无来源输出、看门狗和每笔产生的响应数。F06 条件未触达、豁免、掩码及手写谓词行为保持一致。

**最低验收集**包括无反压连续传输，停顿 1、8、100 拍，接受沿改数或撤回 valid，C0 接受/C1 可用/C9 完成，零延迟，最后合法拍、晚一拍和永久无响应，满队列同拍进出，重复 payload，复位中断尚未接受的驱动，冲刷两笔，kill 非队首，同拍取消与新请求，RM 静默和全取消。带标签及无标签 DUT 分别验收，固定延迟旧工程保持兼容。

### 2.4 E03、D03、D04、D09、D10 的事件与四态证据

[当前 Issue](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/sim/audit.hpp#L11-L27) 记录 kind、channel、txn、cycle、field、expected 和 actual。[生成器](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/core/generator.cpp#L290-L328) 用 `%0h` 输出数值，F06 比较前还会清零掩码外的位。十六进制字符无法唯一恢复混合未知位在四位组中的位置。只靠这条首错不能还原逐位 X/Z、原始总线、绝对时间或首错前后 32 拍。

建议由 E01 和 E03 共同定义并由正式 TB 产生版本化事件。以下为候选结构，需保留 V1 日志兼容。

```json
{
  "schema": "svut.event.v2",
  "run_id": "...",
  "task_id": "...",
  "event_seq": 175,
  "domain": "core_clk",
  "epoch": 2,
  "tick": 42,
  "sim_time_fs": "425000000",
  "sample_region": "preponed",
  "channel": "ADD",
  "input_seq": 17,
  "beat": 1,
  "event": "COMPARE",
  "field": "result_o",
  "width": 33,
  "expected": {"value":"000000001","x_mask":"0","z_mask":"0"},
  "actual": {"value":"100000001","x_mask":"0","z_mask":"0"},
  "compare_mask": "1ffffffff",
  "result": "DIFF"
}
```

- 记录声明范围、符号、小数位、类型布局、原始值、有效掩码及比较结果。可采用无损四态位串或 `value + x_mask + z_mask`。验证掩码互斥、宽度和填充，不能把原始未知位显示成 0。
- 关联键包含 run、task、domain、epoch、channel、input_seq、beat、field。同拍不同来源用稳定序号排序。缺失字段允许为空，无来源 EXTRA 不得伪造输入序号。旧日志无法还原的位和时间明确标为未知。
- 统一仿真全局时间、域内 tick、时间精度、驱动与采样沿、复位代次和 NBA 更新位置。首拍、尾拍、接受、首次有效、响应完成、检查各有独立事件。
- 真实波形优先，缺失时使用连续采样窗口，再降级到事务轨迹。明确显示来源和缺失原因，禁止补画未采集电平。UVS 的原生数据库、VCD、FST 分别验证读取和跳时能力。
- [diagnostics.cpp:11](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/gui/diagnostics.cpp#L11) 已有 512 KiB 尾部文本、8192 行长和 2000 条展示限制。建议分层保留全部必要计数及首错、有限的首错前后窗口、显式启动的详细追踪。界面截断不改变计数和审计，原始证据丢失必须影响结论。
- 建议指定机器上以百万行日志测量加载时间、峰值和常驻内存。普通模式增量内存初始目标 128 MiB，索引就绪后定位 P95 ≤ 200ms。覆盖后台取消、超长行、文件被替换、达到容量上限和首错位于早期日志。

### 2.5 E04 后端能力与签核边界

正式 TB 使用 class、virtual interface、mailbox、clocking block、动态队列、covergroup、SVA 和事件同步。[Icarus 四态证据](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FIELD/acceptance.md#L28-L32)来自抽取逻辑。[Verilator 生成类台](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/tests/obligation_regression.py#L94-L104)对虚接口事件和 `const ref` 队列进行了临时适配。不能从这些证据直接推导未经修改的完整 TB 可在所有开源工具运行。

| 等级 | 证据范围 | 允许显示 |
|---|---|---|
| L0 | 静态解析和编译 | 编译检查通过 |
| L1 | 轻量功能运行 | 功能冒烟通过 |
| L2 | 正式生成 TB 的已验证子集 | 指定能力范围通过 |
| L3 | 完整环境、四态和所声明断言的实际运行 | 已验收范围内签核 |

按 UVS、VCS、Xcelium、Verilator、Icarus 的具体版本和编译开关登记 class、虚接口、mailbox、clocking、四态、SVA、覆盖率、波形、退出码及错误传播。区分支持、有限、未支持和未验证。能力未知不得默认支持。

- Wave 1 先用正式生成工程做小规模兼容实验，尽早反馈 P08 和 S13 的模板设计。
- Wave 2 至少在一个开源后端完成 ALU 和 Ready/Valid 工程的正式轻量配置，用户无需手改生成结果。正常对照通过，数据翻转、漏检及协议错误可检出。
- 缺少四态或断言能力时拒绝对应签核，显式显示降级。各入口输出相同的实际能力和配置。商用工具证据单独留给 V01。

## 3. 已验收 43 项的继承范围

[历史主审记录](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/REVIEW.md)与下面各包验收报告共同界定既有结论。MASTER_PLAN 的 31 项直接复用、12 项汇流复用可保留。原 ID、算法、测试和审批记录继续有效，新组合行为在相应 v2 需求内复验。

| 交付包与证据 | ID | 已验收范围 | 后续联测 |
|---|---|---|---|
| [BUILD](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/BUILD/acceptance.md) | B01 | Linux GCC、Qt 构建修复 | B02 后的 CI 基线 |
| [FAULT](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FAULT/acceptance.md) | T01–T03 | 独立 ALU 夹具，63 项故障矩阵 | 正式生成 TB 重放关键变异 |
| [FIELD](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FIELD/acceptance.md) | F01–F05 | 类台、隔离四态、逐字段计数 | 动态协议和完整四态联仿 |
| [OBS](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/OBS/acceptance.md) | O01–O04 | 单根物理 valid、固定到期窗口及抽取环境 | 多通道、动态窗口及完整顶层传播 |
| [CHECKS](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/CHECKS/acceptance.md) | A01–A04、I01、R01–R02 | 审计、filelist 展开、清单与差异 | V2 事件、多文件顶层选择、参数求值到生成 |
| [DEBUG](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/DEBUG/acceptance.md) | D01–D02 | Qt 首错和历史上下文 | 宽度、波形身份和运行上下文 |
| [STIM](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/STIM/acceptance.md) | S01–S04 | 1–256 位、demo_alu 回放 | 通用输入与正式 TB |
| [REPLAY](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/REPLAY/acceptance.md) | R03 | 相同输入下单任务重跑，不自动恢复旧源码 | 多后端、参数矩阵和外部模型 |
| [BIND](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/BIND/acceptance.md) | I02–I03 | 候选、分组、手工覆盖和 JSON 重载 | 实际应用至 IR、生成和采样 |
| [IMPACT](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/IMPACT/acceptance.md) | I04 | 受支持模板的静态引用索引 | 增加 IR、条件义务、位域及模型引用 |
| [WRITE](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/WRITE/acceptance.md) | I05 | 回写事务、共享 RM 与故障注入 | 多文件迁移和版本竞态 |
| [TRIAL](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/TRIAL/acceptance.md) | I06 | 隔离副本试跑，外部 RTL 保留原引用 | 外部输入变化和脚本执行边界 |
| [TIMING](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/TIMING/acceptance.md) | P01 | 固定延迟计划轨迹 | 实际事件与动态时序 |
| [FLOW](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/FLOW/acceptance.md) | P03–P05、S10 | 39 正例、43 负例，独立组件 | P08 正式生成及无标签匹配 |
| [VECTOR](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/VECTOR/acceptance.md) | S06、S09 | CSV/TXT、算术边界 | 任意受支持端口和操作码 |
| [EDITOR](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/EDITOR/acceptance.md) | S08 | 25 拍、13 次比较、复位取消 1 笔 | 工程绑定、手绘和批量编辑 |
| [TRIAGE](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/TRIAGE/acceptance.md) | D06–D07 | CLI 聚类和可比历史 | 由运行清单生成可信索引及精确组重跑 |
| [OBLIGATION](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/OBLIGATION/acceptance.md) | F06 | 8 组四态、23 组生成类台及审计 | 动态协议、IR 和商用完整 TB |

**三个容易扩大解释的边界**

1. [bind](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/core/bind.cpp#L27-L29) 只读工程状态并输出候选。[driver 和 monitor](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/templates/tb/env/dut_if.sv.tpl#L49-L57) 及[自动 SVA](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/core/generator.cpp#L184-L202) 仍使用 posedge。应以真实下降沿 DUT 核对手选 clk_b/negedge 后的生成、预览、采样和断言。
2. I01 支持的 filelist 语法不能证明 GUI 已完成多文件顶层选择、实例化求值和生成。E06 需验证从嵌套列表至正式工程的整条路径。
3. F06 的应检分母独立于 RM。P08、P09、F08、F10、F11 都应复用这个原则。保留[七组审计样本](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/evidence/obligation-audit.log)，尤其是 silent_all 的五次漏检、unreached 的 INCOMPLETE 以及同拍不同输出索引的独立计数。

## 4. 新增 16 项的逐项补充

### 4.1 B02、E06、P08、S13、D08

**B02 单栈冻结。** [embed.cmake](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/cmake/embed.cmake#L7-L21) 已将原生内置 Makefile 的 Python 调用替换为 `svut uvs compile/regress/report`。但 [旧 CI](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/.github/workflows/test.yml)、[parity 测试](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/CMakeLists.txt#L148-L165)、field 和 obligation 回归仍调用旧生成器。[cutover.py](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/tests/cutover.py#L27-L63)也依赖真实旧工程升级样本。

- 冻结 `gen_sv_ut.py`、`core/`、`gui/` 的产品功能，明确共享模板的历史快照和外部 `-t` 模板支持边界。新增能力只由 C++20 交付。
- Python 测试、打包、旧工程构造及 F11 模型可以继续使用。把旧工程兼容性与新功能测试分开，不能删掉负例来消除 parity 失败。
- 测试已安装的 CLI、Studio 在无旧生成器源码时可用。升级保留模型、草稿、历史，冲突拒绝写入。CI 分列原生、旧版兼容、独立 SV、GUI 和商业现场任务，逐项列出因工具缺失而未注册或跳过的测试。

**E06 统一工程 IR。** 按 2.2 的五个步骤逐项验收。旧配置、受保护 SV 和运行身份之间的权属须先固定，再开展各插件的写入功能。

**P08 弹性协议。** 按 2.3 验收，至少一款无标签弹性流水线和一款带标签 FIFO。要求由 `svut` 直接生成，无需手工复制 examples 文件。driver、monitor、RM、SCB、coverage、audit 和 Studio 都能辨认通道模式、请求与响应方向、稳定性错误及复位策略。

**S13 通用场景。** [scenario.cpp](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/core/scenario.cpp#L113-L168) 和 [vectors.cpp](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/core/vectors.cpp#L24-L31)仍以 `reset | valid | opcode | a | b` 为核心。保留数值解析、确定性随机数和旧格式，新增通用语言、端口绑定、向量编译、正式 SV 驱动和运行审计五层验收。

- `scenario.stim`、`scenario.memh` 配套建议的 `scenario.layout.json`。记录格式版本、IR/DUT/参数身份、端口、宽度、有符号性、方向、位偏移、时钟域、复位极性、总拍数、seed 和数据摘要。拒绝错用向量、丢行、重复映射及静默截断。
- 区分绝对采样拍、等待握手的事务和复位/flush/背压控制事件。反压时明确暂停事务、保持数据、周期表冲突报错的规则。禁止随机和定向驱动同时拥有同一信号。
- 测试 demo_alu、三输入非等宽且 5 位 opcode 模块、65/129 位总线、无 opcode FIFO 和独立 ready 控制的模块。CLI 与 GUI 逐字节对照，正式生成 TB 核对接受、气泡、取消、排空及比较数。S01 激励上限与 D03 显示上限分别声明。

**D08 聚类与重跑。** [Studio 失败回填](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/gui/simulation.cpp#L1442-L1450)会分别收集 case 和 seed，[回归入口](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/sim/regress.cpp#L123-L128)会做笛卡尔积。若组内只有 `(tc_add,1)`、`(tc_xor,2)`，回填两份独立列表将多跑两项。建议复用[逐任务排队路径](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/gui/simulation.cpp#L2045-L2075)。

- 重跑保留原任务配对、参数、事务数、模式、模型及父运行 ID。索引由生产任务和已核实的清单生成，不能只信调用方填写的 model、rules、parameters。
- [triage.cpp](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/sim/triage.cpp#L46-L74) 允许最多 100000 个任务，GUI 批量入口有 1000 个 seed、10000 个任务等限制，可见表格为 2000 行。应用分页和分批调度，显示计划、完成、跳过及其原因。
- 复跑 2011 项旧样本，6 组、2010 个重试键保持一致。2005 个成员的单组全量调度。另测稀疏组合、取消、缺测、不可比、未验证和故障改变，`not_run` 不能显示为已解决。

### 4.2 D09、D10、E08

**D09 位域解码。** 自动 SV 类型解析和手工布局分别验收。支持范围明确到 packed struct、嵌套、typedef、已知宽度 enum、参数位段、有符号字段、升降序声明。无法解析的 union、动态数组或条件编译保留原文并请求映射。检测越界、重复名、重叠、空洞和保留位。导入规则核实类型摘要与参数身份。

```systemverilog
typedef struct packed {
    logic [7:0]  opcode;
    logic [15:0] addr;
    logic [31:0] data;
    logic [7:0]  crc;
} descriptor_t;
```

按以上 64 位样本分别改变 crc、addr[15]、跨字节位及 X/Z，再用主表要求的 128 位和嵌套样本验证。界面同步指向具名字段、总线位、原始声明、比较掩码和期望/实际值。参数变化使不再适用的旧规则失效。

**D10 微波形。** 首错前后各 32 拍，最多 65 拍。以 16/64/128 条信号和不同文件大小分档。热索引窗口 P95 ≤ 200ms，冷启动索引另计。固定时钟、复位和握手轨，标记反压、接受、完成、取消和多拍索引。期望与实际并列，X/Z 用纹样，掩码外淡化。游标同时测时间差和拍差，联动 D03/D09。验证运行开头、末尾、复位边界、无实际拍、波形已替换和无采集时降级，缩放和平移不阻塞主线程。

**E08 热复测。** 分解保存感知、文件稳定、依赖分析、编译、仿真、审计和界面刷新耗时。测试原地写、编辑器原子替换、头文件、嵌套列表、宏、增删文件、模型、端口变化、连续保存、构建期间重写和网络目录。监听只负责提示，缓存复用由 E02 重新核定。接口变化先进入 I04，冲突禁止覆盖。热复测创建子记录，保留失败 case、seed 和前后首错。1 秒感知与 10 秒重跑分别验收。

### 4.3 F10、P09、P10、F11、S14、U05

**F10 自动 SVA。** [原始基线已有自动 X/Z 检查](https://github.com/MingleChan/gen_sv_ut/blob/05fe9f5d654a1f08614f8a6d9166acc720dbc231/templates/tb/sva/dut_sva.sv.tpl#L14-L28)。开发版还有[掩码处理](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/core/generator.cpp#L184-L202)、[断言错误计数](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/templates/tb/env/dut_pkg.sv.tpl#L21-L27)和[环境终判](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/templates/tb/env/dut_env.sv.tpl#L167-L185)。应修订 MASTER_PLAN 第 288 行“原本为空”的描述，保留用户扩展区，扩展协议配置和事件传播。

| 建议规则 | 适用条件与验收重点 |
|---|---|
| RV_VALID_HOLD、RV_DATA_STABLE | 被反压至最终接受沿保持，明示 reset、kill、flush 例外 |
| RV_CTRL_KNOWN、RV_DATA_KNOWN | 控制已知，有效拍有效位无 X/Z，F06 掩码一致 |
| RESET_CONTROL、RESET_RELEASE | 仅对指定信号检查复位目标值、极性和释放后的合法时限 |
| RESPONSE_BOUND、NO_SPURIOUS_RESPONSE | 已声明响应上限和来源关系 |
| FIFO_LEVEL_RANGE | 绑定容量及水位信号后生效 |

每条规则启用、关闭、正例、变异反例分别留证。报告规则 ID、实例、时间、通道、源码位置。SCB 与 SVA 同报时保留两个来源和同一故障的关联。无效拍数据、非零复位值不得被通用归零假设误报。pyslang 静态通过与真实执行触发分开登记，后端不支持时明确拒绝或降级。

**P09 控制面与数据面。** 分开验收寄存器描述、APB 主设备、AXI4-Lite 主设备、控制数据协同和黄金状态同步。

- APB 明确版本、SETUP/ACCESS、PREADY 等待保持、PSLVERR、对齐、选通适用性、超时、复位和等待期间不重复写。
- AXI4-Lite 覆盖 AW 先、W 先、同拍、B 反压、AR/R、BRESP/RRESP、WSTRB、最大 outstanding。不能假设 AW 与 W 同拍到达。
- 写 MODE，等待成功响应及声明的生效延迟，更新独立参考模型后发数据。写失败应中止或按明确策略处理。测试部分写、RO、W1C、跨复位和配置未生效反例。
- P09 定义协议与基本字段语义。S11 据此自动生成读清零、非法访问、复位值、保留位及组合覆盖测试。

**P10 外设桩。** 独立自测行为模型，防止 DUT 与期望共用同一错误实现。提供按周期记录地址、掩码、数据和状态的可选日志。

| 外设特性 | 必须定义 |
|---|---|
| 地址与深度 | 数据宽度、地址单位、非二次幂、未知地址及越界 |
| 读写 | 组合读、同步读、延迟、全字/字节/位掩码写 |
| 冲突 | 同址 read-first、write-first、no-change 或非法，双口同址写策略 |
| 初始化与复位 | 全零、固定值、文件、未初始化。输出复位和清空存储分开 |
| 背压 Sink | 独立 seed、概率及最大连续停顿 |
| Req/Ack | 响应延迟、重复请求、超时、复位和取消 |

**F11 外部黄金脚本。** 首版建议支持确定性输入预生成和实际接受轨迹采集后离线比对。实时双向协同另行评估。后者必须说明最终判定等待离线比对完成，原始仿真终态不能提前放行。

- 输入输出至少带模型版本、参数组、通道、epoch、input_seq、output_beat、字段、宽度、符号、值和掩码。宽整数用无损字符串。未接受请求不能推进有状态模型，复位和 flush 的处理由契约规定。
- 由脚本提供期望，工具独立审计义务和消费情况。退出码 0 不免除内容校验。用 Python 完成无需手写 SV RM 的端到端比对，MATLAB 和通用 CLI 各按实测能力登记。
- 导入时不自动执行外来命令。首次运行展示解释器、脚本、参数和输入范围。使用参数数组、独立目录、超时和输出容量限制。复现清单包含脚本摘要、解释器版本和模型依赖。
- 覆盖解释器或脚本缺失、崩溃、超时、空文件、旧产物、重复键、缺行、多行、缺列、宽度溢出、错误代次、参数版本和非法值。均阻断通过。

**S14 手绘激励。** 文本、表格、波形共享一个场景模型和同一个编译器。DUT 输出只读，时钟由域配置管理，只有 TB 驱动的 ready 允许绘制反压。复位、valid、payload、总线定值、范围编辑和未知态遵守后端及协议约束。展开随机或重复块时提示语义变化。

验收文本到表格再到波形的语义往返、GUI/CLI 字节一致、一次拖动 20 拍单次撤销、反压期间非法改数、65536 拍分块渲染、参数变化后重新校验。非法草稿不得导出上次成功向量冒充本次结果。

**U05 五个 Blueprint。** 每个交付 RTL、IR、时钟复位、场景、独立黄金模型、必检义务、断言、正常及变异运行、诊断、覆盖、重跑与移交说明。验收三步完成生成、预览和运行。建议 Wave 2 提供前两个，Wave 3 补齐。

| 示例 | 教学目标 | 内置故障 |
|---|---|---|
| 流水 ALU | 固定延迟、算术边界、掩码 | 进位丢失 |
| RV FIFO | 反压、队列、复位 | 满标志提前 |
| CSR + Datapath | 控制与数据协同 | 配置未生效 |
| 仲裁器 | 多路请求、轮询和公平性 | 饥饿或优先级错误 |
| SRAM | 外设响应、读延迟和写掩码 | 字节写错误 |

### 4.4 E07、C05

**E07 参数矩阵。** 例 `W=[8,16,33]`、`DEPTH=[1,3,16]`、`PIPE=[0,2]` 组合成 18 组。每组 2 个用例、5 个 seed 共 180 个任务。执行前预估数量，支持约束过滤、指定组合、最大并发、license、内存与磁盘预算、取消、失败后继续和中断恢复。

每组重新求值参数、端口、位域、向量、黄金模型、掩码、协议、编译指纹和产物路径。测试 W=8 黄金值误配 W=33、DEPTH=1 地址位宽、PIPE=0 组合路径、同名波形覆盖、编译失败隔离和缓存串用。矩阵区分 COMPLETE、FAIL、INCOMPLETE、TOOL_ERROR、NOT_RUN、CANCELLED 和 INVALID_CONFIG，过滤项不能算通过。

**C05 代码覆盖率反标。** 先验收已验证文本格式的行与分支数据，再接 Verilator 实际导出、授权 UVS 数据、具备可靠来源的翻转和 FSM 指标。LCOV 常用记录不能保证提供硬件翻转或 FSM 信息。

记录工具与版本、指标、运行、参数、源摘要、实例、文件行列、分支/状态 ID、命中次数、排除理由及可用性。界面区分已覆盖、未覆盖、部分覆盖、已排除、无数据和源码过期。不能将缺数据计入分母。至少测试部分分支、同文件不同实例、文件改动但路径行号不变、无法映射的宏和混合版本导入。

## 5. 原有 31 项待实施需求的补充

### 5.1 调试和桌面

| ID | 补充判据 |
|---|---|
| D03 | 1/3/7/9/33/65/128/257/1024 位样本，最高位差异、符号扩展、混合 X/Z、填充、掩码和 Q 格式。未知值不显示误导性十进制数 |
| D04 | 同拍多事件稳定排序、跨复位隔离、同序号不同通道、多 beat、取消及采集缺失。区分计划与实测 |
| D05 | 分别验证 UVD/Verdi/GTKWave 启动、文件指纹、精确时间换算、信号组和人工降级。含中文空格路径 |
| U01 | 接入、协议、激励、运行、调试、覆盖共享参数、任务、通道、事务、字段与时间窗。保留旧页、撤销和 Ctrl+K，切工程清空旧状态 |
| U02 | 1920×1080、1280×760、800×560、4K，100/125/150/200% 与混合 DPI，深浅主题、长文本、键盘及文字图标双编码 |
| U03 | 矩形粘贴、空单元格、尾随制表符、只读列、重复行、越界。100 行一批，错误全批回滚，合法批次一次撤销 |
| U04 | 常驻项目、参数、草稿/磁盘/历史、后端、执行、审计、验证资格和版本。RTL、头文件、宏、IR、模板、模型、场景和工具变化有明确失效规则，历史原判保留 |

### 5.2 引擎与交付

E01、E03、E04 分别按 2.1、2.4、2.5 验收。另两项如下。

**E02 编译缓存。** 复用 [cache.cpp](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/sim/cache.cpp#L58-L95)、[inputs.cpp](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/sim/inputs.cpp) 和 [reproduction.cpp](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/native/gui/reproduction.cpp#L40-L85) 的输入身份基础。输出命中依据、首个变化文件或字段及完整 JSON 差异。保留构建前后核查和未产生新可执行文件时的报错。

| 变化 | 策略 |
|---|---|
| 仅 seed、运行期事务数 | 一般可复用编译，运行身份改变 |
| 运行时加载向量 | 编译可复用，运行身份改变 |
| 编译期嵌入向量、RTL、头文件、编译器、编译选项 | 编译失效 |
| 参数、宏、波形或覆盖开关 | 按实际生效阶段判断 |
| 依赖无法解析或证明一致 | 保守重新编译 |

**E05 失败证据包。** 诊断包保存摘要、首错、配置身份和脱敏日志。复现包追加运行清单、向量及必要配置。完整工程包再按用户授权选入 RTL、模型和波形。说明自包含程度、缺失外部文件、工具版本、授权要求和无 Studio 复现条件。检查解包路径、清单完整性、日志和宏参数中的凭据及私有绝对路径。附件丢失时保留历史判定，明确当前复现资格。

### 5.3 协议与场景

| ID | 补充判据 |
|---|---|
| P02 | 整数拍、非负范围、延迟 0、重复和非升序延迟、多拍输入、自定义首拍、早于输入收齐。拖动不得重排 beat 身份导致 F06 义务错绑 |
| P06 | 定义 ID 宽度、同 ID 在途深度、重用、最后响应和容量。不同 ID 乱序允许，同 ID 越序和未知 ID 阻断 |
| P07 | 每域时钟、相位、边沿、复位代次、本地 tick、全局时间精度和显式跨域关联。无 CDC 签核承诺 |
| S05 | 分开第 N 次驱动、接受、完成。阻塞 3 拍后覆盖第 5 笔，超时保留拒绝原因和已完成前缀 |
| S07 | 定义并行和汇合、资源占用、同拍多源写、循环上限、死锁及预算。冲突定位行列 |
| S11 | 与 P09 共享字段描述，生成读清零、W1C、非法访问、保留位、复位及字节选通组合 |
| S12 | 明确 AXI 子集、地址单位、长度、LAST、WSTRB、4 KiB 边界和独立通道停顿，错误定位到 beat 与 ID |

### 5.4 黄金模型与失败缩减

- **F07 定点计算。** 声明二进制补码、总宽、小数位、中间位宽、符号扩展及截断位置。指定 RNE、RTZ、Floor、饱和或回绕、绝对误差或 ULP、边界等号、除零和 X/Z。独立高精度整数参考验证正负半 LSB、上下界外一位与等容差样本。
- **F08 离线黄金。** 用参数组、通道、epoch、input_seq、beat、field 匹配。行序可变，重复键、缺键、未消费行、错参数、旧场景、位宽溢出阻断。跨复位序号重用、掩码、豁免、未触达与 F06 一致。
- **F09 DPI-C。** 指定 ABI、函数签名版本、动态库与平台、宽总线及四态转换、初始化/销毁/复位、多实例隔离和错误码。异常不能跨 DPI 边界。缺库或版本不兼容必须报工具错误，模型及依赖进入复现身份。
- **R04 序列缩减。** 在次数或耗时预算内保留可重复复现的最短已知候选，报告局部最小判据与预算状态。有限预算的 Delta Debugging 不能保证全局最短。签名含故障类型、通道、字段/规则、beat、参数和相对时序，允许绝对周期前移。以 50 拍样本测试保留复位、初始化、配置、依赖，拒绝不同故障、超时和漂移。保留原始序列、候选及尝试记录。

### 5.5 覆盖与回归

- **C01** 分开配置权重、生成、驱动、接受、取消、计划输出、实际完成、完整比较事务及 REQUIRED/CHECKED/MISSED。一个输入可对应三个输出、六次字段比较，转化率只能使用相同单位。验证 100 驱动、70 接受、60 比较和零分母。
- **C02** 定义单值、范围、边界、复位、停顿、序列及交叉 bin，明确 ignore、illegal、waiver、最小命中和首次命中索引。注明采样阶段，分开展示已激励和已验证覆盖。
- **C03** 草稿列出缺口来源、冲突约束、seed 和差异。不可满足时明确提示，确认前不写 SV，重跑真实命中才关闭。功能覆盖与代码覆盖分别处理。
- **C04** 校验 DUT、参数、模型、规则、覆盖定义、后端能力和运行身份。run ID 幂等导入，不同配置并列展示，失败任务标记来源，缺测和不可用指标不得造成伪全覆盖。

### 5.6 离线辅助

| ID | 补充判据 |
|---|---|
| M01 | 默认零外发、项目白名单、实际脱敏请求预览、可取消和审计记录，本地模型不隐式回退远程 |
| M02 | 每条事实引用 run、事件、文件及行号，区分推测与验证建议。证据缺失明确说明 |
| M03 | 以经确认的规格生成草稿，语法、正反轨迹、范围、冲突及写回预览通过后再确认写入 |
| M04 | 去重并区分候选、已执行、真实命中与无法验证。未执行建议不得增加覆盖率 |

AI 不能自动改变判定、豁免义务、修改黄金值迎合 DUT、关闭断言或未经确认覆盖工程。RTL、注释、规格和日志作为待分析数据，不赋予执行权限。

## 6. 依赖与五波次出口建议

建议区分硬依赖、集成联测和现场验证。以下为建议新增的依赖或联测关系，已通过项仍按原始批准范围保留。

| 需求 | 建议追加 | 原因 |
|---|---|---|
| E06 / P08 / S13 | I02 I03 I05 / E01 F06 / I03 | 工程权属、真实输入义务和端口绑定 |
| D08 / D03 / D04 / D05 | R03 E03 / E01 E03 / E03 P08 / E04 | 精确重跑、四态证据、协议事件和波形能力 |
| U04 / E02 / E08 | E06 / E06 / E01 U04 | 来源、编译身份与结果失效 |
| P02 / S14 / F08 | E06 I05 / S05 / P08 | 延迟回写、握手编辑与动态序号 |
| F10 / F11 / U05 | E04 E01 F06 / R02 / E04 U01 U04 | 断言、模型复现和首跑资格 |
| E07 / R04 / C02 / C04 / C05 | E04 R02 / R03 E01 / S05 / E07 / E06 | 参数、签名、反压、覆盖合并和源码身份 |
| E05 / P06 / P07 / F09 / M03 | E01 E06 R03 / P08 / P08 E06 / E04 E06 / F10 I05 | 移交、正式协议、DPI 和草稿回写 |

1. **Wave 1** 先做 B02、E01，冻结 E06 迁移和 E03 事件契约。提前试验 E04 最小正式工程，再做 P08、S13、D08。出口要求无 Qt 构建、旧工程迁移回滚、两种端口结构、固定与无标签弹性协议均可从生成走到审计和精确重跑。
2. **Wave 2** 先做 D03、D04、U04，再做 D09、D10、D05，完成 U01、E02、E08 和 E04。用 ALU、FIFO 两个早期 Blueprint 复核真实失败、波形定位、RTL 修改、同种子重跑和历史对比，启动现场试点。
3. **Wave 3** 完成定点与离线黄金、脚本、SVA、握手场景、CSR、外设桩和编辑器。五个 Blueprint 均交付正常样本、变异样本和可复现证据，补验商业 SVA。
4. **Wave 4** 参数矩阵至少 3 组 × 2 用例 × 多种子。覆盖缺口须由真实执行关闭，缩减后故障可复现，证据包在第二个目录可核验，跨屏幕及工程不串状态。
5. **Wave 5** 高阶硬件验证与离线辅助可分别立项。按真实模块需要安排乱序、多时钟、DPI 和离线模型。

统一 project、revision、build、run、task、parent_run、parameter_set、model 和 rule_set 身份。区分 64 位场景 seed、32 位清单及聚类 seed 和后端 seed，保留原始拼写，禁止隐式截断。明确脱离 Studio、脱离源码仓库、脱离 svut 可执行文件三个运行等级，当前内置 Makefile 仍依赖 svut。

## 7. 现场验收与产品指标

**V01 分两轮。** 首轮在授权 UVS/UVD 环境复核 demo_alu、部分漏检、同 X、单侧 Z、物理多发漏发、迟发、末拍、复位、静默 RM、掩码、条件未触达、旁路及排空超时。第二轮加入 IR、P08、S13、F10，检查 SVA Reactive 区顺序、完整四态类环境、波形跳时与参数覆盖。保存工具版本、配置、工程摘要、命令、原始日志、波形引用、JSON、JUnit 和桌面对照。其他商用后端单列资格。

**V02 分阶段交叉试用。** 至少五名真实设计师平衡新旧版顺序，分别完成示例、自有 DUT、故障定位、同种子修复及移交。后续追加 CSR、模型、扫参、覆盖和 E05 交付。记录人工、排队、编译、仿真、解析、指导、误操作和正确定位结果。报告原始数据、中位数、最慢值和独立完成率，小样本 P95 仅作参考。

| 指标 | 建议条件 |
|---|---|
| 首跑 | 工具已安装，Blueprint 到可查看结果 ≤3 分钟，准备好的自有简单 DUT 首次有效运行 ≤5 分钟 |
| 首错定位 | 从看到失败到正确事务、字段和原因类别 ≤30 秒 |
| 热复测 | 稳定保存后 1 秒感知，预热小型工程启动到新结果 ≤10 秒 |
| 移交 | 从选择失败到可核验证据包 ≤2 分钟 |
| 微波形 | 索引就绪后首错窗口 P95 ≤200ms |
| 零假通过 | 已声明且后端具备能力的固定故障矩阵中漏报、正常对照误报、损坏证据放行、越权签核均为 0 |

回归覆盖组合、固定流水、异宽有符号、多输出、无标签弹性、带标签和非二次幂 FIFO、APB、AXI-Lite、SRAM、packed struct、仲裁器、多 ID 和双时钟。每个负例核对原因、周期、字段和计数，编译失败不能抵作设计故障命中。

## 8. 文档和状态治理

- MASTER_PLAN 的 69 项为概念能力，旧 76 项请链接[固定历史主表](https://github.com/MingleChan/gen_sv_ut/blob/1c9f668e2d66e1b932381e432189f4014a4151a2/docs/delivery/spec.psv)，92 项主表使用唯一实施 ID。建议概念编号加 MP- 前缀避免 V01/V02 重名。给 14 组能力补最终实施 ID，说明 H04/H07 分拆、E04 升级及 P08/D08 汇流与 16 个新增 ID 的关系。
- M0–M4 作为理论顺序，Wave 1–5 作为执行依据。Y02 排在 M1 却依赖 M2 的 H07，建议提前交付两个示例。补齐总线画像、仲裁器、Hex、定点舍入、代码覆盖合并、4K 和商业 SVA 的落点。未经测量的 80% 收益及 70%–85% 复用率标为待验证假设。
- REVIEW 中 28 处相对链接涉及 26 个开发版目标，建议固定到开发提交。将第 63 行旧排期标为历史，现行第一批按第 73 行 B02、E01。区分历史 94 组和最新 117 组审计证据，构建命令注明在开发版运行。
- status.py 的内存反例显示未知依赖、循环可拒绝，P9、空依赖、重复依赖、空包、纯空白规格和已通过项依赖待实施项仍能通过。建议校验七列表头、ID、优先级、必填列、波次、批准冻结和证据版本，错误定位行列。43 项中 23 项功能域与交付包名不同，应分别建模。
- 规划和开发模式显式区分，避免根据任意包目录存在推断证据检查范围。纯规划树已移除源码，向开发版同步时只传递审核过的规划文件。
- 单项 design 写清范围、数据、正常与异常流程、兼容和资源边界。tests 逐例记录版本、输入、预期、实测和证据。acceptance 分列组件、集成、现场、未测范围和主审结论。

建议保持 92 项编号。若后续拆项，可另评估 E09 统一事件、E10 正式工程故障矩阵、I07 多文件接入、S15 仲裁器、R05 外部模型复现和 F12 无标签匹配能力。目前优先把这些职责落实到已有需求，首批以 B02 和 E01 为主，并预审 E06。
