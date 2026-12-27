# 输出义务设计

## F06 输出拍和条件义务

基线为 `63d9580`，对应 [规格](../spec.psv) F06，复用 F02 字段计数和 O02 包首到期表。原生与 Python 生成器共用六份环境模板，分别生成端口位宽、逐元素掩码比较和自动断言的处理语句。

### 如何配置

在 `tb/env/dut_scb.sv` 的 `required_fields` 保留区登记。也可在 `env.build()` 后、`env.connect()` 前调 `env.scb.require_output`。例中 ADD 指令的 `out_lat` 为 `'{2, 0, 2}`，输出为 8 位 result_o 和单比特 carry_o。

```systemverilog
require_output("ADD", 0, "result_o", 'hf, "odd");
require_output("ADD", 1, "result_o", 'hf0);
require_output("ADD", 2, "result_o", 'hf0);
require_output("ADD", 0, "carry_o", '1, "", "保留 bit");
```

在 `tb/env/dut_monitor.sv` 的 `output_conditions` 保留区写输入条件。函数可读 `kind`、`predicate` 和包首 `head`。返回值为一位 logic，未定义名称或 X/Z 结果在求值时记配置错误。

```systemverilog
if (predicate == "odd") return head.data_i[0];
```

| 参数 | 语义 |
|---|---|
| kind、beat、field_name | 指令名、从 0 开始的 out_lat 列表下标、输出或 inout 基础名。相同键重复同值幂等，冲突拒绝。 |
| mask | 默认 `'1` 取元素全宽。1 位表示检查。支持 1 至 1024 位的定宽元素，数组各元素共用一个掩码。零、未知或超出元素宽度的掩码被拒绝。 |
| predicate | 默认空串，表示无条件适用。条件只依赖包首输入。 |
| reason | 默认空串，表示必检。非空表示命中时豁免，使用 UTF-8 文本，拒绝纯空白和超过 1024 字节的理由。 |

连接时从协议表核对指令和索引。配置错误阻断 PASS。禁止和 `+BYPASS_SCB` 并用，同一通道同一字段不能同时配置 `require_field` 与 `require_output`。其他字段仍可沿用 F01。无新声明时沿用原有 FIFO、比较函数、旁路与日志。

### 从输入建立分母

1. `dut_env.connect` 将当前计分板接入 monitor。每个工作采样拍写入 `svut_input_tick`，每个 `is_kind_head` 命中的包首按协议表的原始位置登记全部输出。登记早于输出过滤、RM 扇出和期望产生。连续两个未拉高全局握手的自定义包首也有不同的 tick。
2. 通道内用 64 位包首 tick 和 32 位 `svut_beat` 组成键。monitor 的标签队列按 O02 到期窗口的顺序记录键。三个内置 RM 分别从单拍输入或窗口首项传递 tick，并写入输出索引。自定义 RM 须保留这两个元数据以及原始 txn_id。返回空期望时跳过投递。输出流水号与首错事务号语义保持原样。
3. 配置过的通道只将同键 EXP 与 ACT 送入原计分板。重复或无来源的投递报错。输入条件为假累计 UNREACHED，条件成立且有理由累计 WAIVED，其余登记待检。只有待检项参与 F06 检查。显式豁免不抵消 RM 主动开启的普通检查、缺失的输出事务或其他字段错误。
4. 配对时对私有副本逐元素清零掩码外的位，保留掩码内 X 和 Z 的区别。检查位关记 MISSED，开记 CHECKED，任一端未知记 UNKNOWN，四态不等记 DIFF。一个数组每拍每项至多计一次。随后虚比较、旧字段审计和差异表读取同一对副本。自动 X/Z 断言的失败动作仅在该时刻所有输出认领均交由该端口的严格检查时让计分板判定。空拍、其他端口、用户断言和 O02 物理有效观察保持独立。
5. 复位清理到期标签、在途配对和待检计数，保留已结算结果。收尾时剩余待检全部计入 MISSED，即使双方都没有投递。缺期望首错为 SKIP，缺实际为 MISSING。未配对或任一严格检查失败经 `scb.check_and_report()` 和原环境传到顶层。

### 证据

每条规则按声明顺序打印一次，`REQUIRED = CHECKED + MISSED`。从未遇到对应指令时保留零行计数。UNREACHED 与 WAIVED 均不进入分母。MASK 是有效十六进制掩码，REASON 是理由的 UTF-8 字节十六进制或短横线。首错在汇总前，原 FIELD 行和尾标在新汇总后，两组各自计数。没有新声明时不打印新尾标。

```text
[SVUT_OBLIGATION_V1] CH=ADD BEAT=0 FIELD=result_o REQUIRED=1 CHECKED=0 MISSED=1 UNKNOWN=0 DIFF=0 UNREACHED=1 WAIVED=0 MASK=f REASON=-
[SVUT_OBLIGATIONS_END_V1] COUNT=1
```

### CLI 审计

native/sim/audit.cpp 为两种汇总分别核对尾标计数，按指令、输出索引和字段去重。拒绝同通道同字段的旧声明与新规则重叠，检查计数恒等式、非零掩码和 UTF-8 理由。JSON 的 obligations 与 fields 分列。豁免理由以 reason 展示并保留 reason_hex。仅豁免不能得到 COMPLETE。缺失尾标的成功日志为 UNVERIFIED，计数矛盾为 INVALID，存在差异或未知态为 FAIL。完整且无实际失败的日志若存在漏检或整条规则从未触达，结论为 INCOMPLETE。
