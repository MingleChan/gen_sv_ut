# FIELD 测试记录

基线 05fe9f5。Linux，GCC 14.2.0，Python 3.12.14，pyslang 12.3.0，Icarus Verilog 和 vvp 12.0，Verilator 5.054。使用主审提供的 /tmp/build/svut，不发起工程构建。以下命令从共享工作区运行。

```bash
cd /workspace/gen_sv_ut
source /tmp/svenv
g++ -std=c++20 -Inative -fsyntax-only native/core/generator.cpp
python3 -B native/tests/field_regression.py /tmp/build/svut --audit --require-tools
# /tmp/vfld 已由主审生成。新环境中先在空目录生成一次
# /tmp/build/svut -f native/tests/field_dut.sv -o /tmp/vfld
verilator --binary -CFLAGS -std=c++20 -Wno-fatal --Mdir /tmp/field-vtest -j 1 --top-module field_scoreboard -I/tmp/vfld/tb/env native/tests/field_scoreboard.sv
/tmp/field-vtest/Vfield_scoreboard +CASE=partial
python3 -B native/tests/field_class.py /tmp/field-vtest/Vfield_scoreboard
```

以上均返回 0。已核对 /tmp/vfld 的 logger、txn、scb 与新生成文件逐字节一致。Verilator 报位宽扩展和截断警告，包括 size 到 64 位参数、队列长度作布尔条件及测试计数比较。未忽略运行时断言。脚本按原始行严格比较事件、汇总与尾标。以下证据分三层。

- **静态**。原生和 Python 分别生成 field_dut、scalar、empty、packed_types、unpacked_types、demo_alu 六组，两个目标文件均逐字节一致。六个工程和独立类台分别经 pyslang 编译，均为 0 错误 0 警告。另以 Python 测试 typedef 封装数组、枚举、两类结构的数组，静态通过。
- **类仿真**。Verilator 执行生成的真实类，直接向通道 FIFO 放入事务后调用 compare_channel、check_and_report。15 个已知值场景均通过断言及日志检查。FIELD_TEST_OK 表示用例符合预期，包含应失败的负例。没有驱动完整 DUT、monitor、mailbox 或 TB 顶层终态。
- **隔离四态仿真**。Icarus 无法编译完整类台，在原 dut_logger.sv 第 34 行等位置报错。field_four_state.py 从生成文件提取函数，改用 packed 事务、存在位、单个规则与计数器，去掉不支持的字符串小写转换和人读 logger。Icarus 对动态下标直接 $isunknown 在全零也曾返回 1，夹具将每个元素先读到同宽 logic [3:0] 再调用。16 个 vvp 用例通过。--audit 将这些原始片段送入 CLI，核对记录及首错。片段无伪造终态，正常或单纯 SKIP 片段为 UNVERIFIED，其余失败片段为 FAIL。

## F01　声明与更新

| 层次及用例 | 期望 | 实测 |
|---|---|---|
| 类 legacy、bypass | 无声明，未检查的进位不影响原通过或旁路 | 均通过，无字段行和尾标 |
| 类 channel | ADD 注册两次，XOR 独立 | 仅一条 ADD 记录，CHECKED=1 |
| 类 invalid | 输入 data_i 和非法通道 9bad 被拒绝 | 错误数 2，返回失败 |
| 类 bypass_conflict | 必检与 +BYPASS_SCB 冲突 | 记录错误并返回失败 |
| 隔离 optional | 合法 _ok9$、无效前缀、空格、连字符及未声明同 X | 名称断言通过，无事件 |
| 两端更新 | 增加端口、预览、重入、故意改区外代码 | 预览不写，保留三处用户区，再次更新写 0 文件，冲突拒写且两文件原样保留 |

另以 git show 读取 05fe9f5 的两个模板到临时目录作为 -t 输入，生成 demo_alu 后在 constraints、randomize 插入注释，换用当前两模板 --update。原生和 Python 均保留注释并新增 svut_cycle 与汇总逻辑。

## F02　字段计数

按 REQUIRED / CHECKED / MISSED / UNKNOWN / DIFF 记录。下列为类仿真，除特别注明外均逐行比对。

| 用例 | 期望 | 实测 |
|---|---|---|
| partial | 两笔匹配，第三笔无实际输出，必须失败 | 3/2/1/0/0，MATCH 2，MISSING 1，返回失败 |
| missing、extra | 单笔残留期望应漏检，单笔实际不扩大分母 | 分别 1/0/1/0/0 和 0/0/0/0/0，均失败 |
| reset | 复位取消先前在途项，仅保留复位后比较 | 1/1/0/0/0，通过 |
| array | 2×2 lanes 与 pad 各计一次 | 两条 1/1/0/0/0，COUNT=2，含 result_o 的旧 FIELDS=6 |

partial 实际机器行如下，首错先于尾标。

```text
[SVUT_ISSUE_V1] KIND=MISSING CH=ADD TXN=19 CYCLE=- FIELD=- EXP=- ACT=-
[SVUT_FIELD_V1] CH=ADD FIELD=carry_o REQUIRED=3 CHECKED=2 MISSED=1 UNKNOWN=0 DIFF=0
[SVUT_FIELDS_END_V1] COUNT=1
```

## F03　部分漏检

| 用例 | 期望 | 实测 |
|---|---|---|
| 类 complete、skip | 相同输入 ff、结果 5a、进位 1，仅切换进位使能 | 完整版通过，关闭版失败，SKIP EXP=1 ACT=1，result_o 实检 1 |
| 类及隔离 mixed | 禁用一笔，随后九笔启用 | 进位 10/9/1/0/0，首错如下。类台 result_o 实检 10，COUNT=2，事务 9 对 1 错 |
| 类 zero | 原有零使能保护继续生效 | 返回失败，SKIP FIELD=- |

```text
[SVUT_ISSUE_V1] KIND=SKIP CH=ADD TXN=17 CYCLE=42 FIELD=carry_o EXP=1 ACT=0
```

## F04　未知值

仅以下隔离四态实仿用于未知值判断。预期与实际逐项一致，UNKNOWN 与 DIFF 两列可重叠。

| vvp 用例 | 期望 | 实测 UNKNOWN / DIFF 及首错 |
|---|---|---|
| known、array | 已知相同通过 | 两例均 0/0，无首错 |
| same_x、same_z | 同未知失败 | 各 1/0，UNKNOWN，分别 x/x、z/z |
| exp_z、act_x、exp_x、act_z | 单侧未知失败且四态不等 | 各 1/1，UNKNOWN，分别 z/0、1/x、x/1、0/z |
| array_x | 同 Z 和另一元素已知差异聚合 | 1/1，实检 1，首错 lanes，z/z |

禁止在二态工具上验收 X/Z。类台只对 Z 赋值用预处理隔离，并在 VERILATOR 下对 legacy_x、array_x、same_x、same_z、act_x、exp_z 直接 $fatal。上述类级四态场景仅经静态编译，仍需支持四态类的仿真器执行。

## F05　首错与兼容日志

| 用例 | 期望 | 实测 |
|---|---|---|
| 类 diff | 首笔 carry_o、result_o 同错，再错一笔，首错唯一 | 只有 DIFF ADD 17 42 carry_o 1/0，保留两个 SCB MISMATCH、输入快照及两个字段的差异 |
| 类所有用例 | clone 后周期仍为 42，ACT 序号 999 不充当输入编号 | 断言均通过，实际首错取输入 17 或队尾 19 |
| 类与隔离 missing、extra | 缺实际拍或输入编号按缺省标记 | MISSING 为 17/-，EXTRA 为 -/42，字段和值均为 - |
| 隔离 diff、legacy_diff、no_cycle | 首错锁定、旧字段差异可定位、未赋 tick 无伪造 | 分别仅第一笔 DIFF、result_o 的 ab/cd、CYCLE=- |

UVS/UVD 及完整四态类仿真没有完成。样本周期由夹具显式写入，实际采样拍对齐由 OBS 和集成测试复核。

### 主审独立复现

增加可选的 CMake 开关 SVUT_CLASS_BENCH。开启后 field_class 在临时目录从正式 CLI 重新生成工程、构建 Verilator 类台并运行 15 组断言。已核对 15 条场景结果及全部 V1 结构化记录与 [留档](../evidence/field-class.log) 逐字节一致。该项只证明两态行为。
