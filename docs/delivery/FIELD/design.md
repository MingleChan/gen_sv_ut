# FIELD 详细设计

以 05fe9f5 为基线，对应 `docs/delivery/spec.psv` 的 F01 至 F05。只改变两个 SV 模板及 C++、Python 生成器的字段部分，继续使用原有 RM、monitor 和按通道配对的 FIFO。配置与统计的生命周期均为单个 `dut_scb` 实例。

## F01　声明必检输出

在生成的 `tb/env/dut_scb.sv` 的 `configure_required_fields()` 内编辑 `USER_CODE_BEGIN: required_fields` 与结束标记之间的内容。例如：

```systemverilog
require_field("ADD", "result_o");
require_field("ADD", "carry_o");
```

构造函数读取旁路参数后调用一次该方法。用例也可在 `env.build()` 后、投递首笔事务前调用 `env.scb.require_field("ADD", "carry_o");`。声明只定义义务，RM 必须独立赋给期望值并置 `exp_txn.check_carry_o = 1'b1;`。不自动补检查位。规则从注册时生效，运行中追加不追溯。

- 按大小写精确匹配通道。空串归一为 `default`。CH 接受 `[A-Za-z_][A-Za-z0-9_$]*`，最多 1024 字节。通道名不需事先登记，名称拼错可能得到零触达。
- `SCB_FIELD_NAMES` 只列非时钟复位的 output 与 inout 基础名，数组不填下标。字段最长 1024 字节。已注册的键保留原计数。输入、未知字段、非法通道和必检与 `+BYPASS_SCB` 并用都置配置错误，记录错误并拒绝通过。空配置保留旧旁路语义。
- 新用户区只加在原来没有标记的计分板。事务原有 constraints、randomize 区名称及默认体保持不动。旧工程用 `--update --dry-run` 预览，再 `--update`。受保护区外发生并发修改时沿用原冲突拒写机制。生成器保留旧占位符和虚方法，新模板须配套更新后的生成器。

## F02　逐字段计数

每个 `dut_scb_chan.required_fields[string]` 保存独立的 `dut_scb_field`。每笔配对先走原 `compare_fields`，再由 `SCB_AUDIT_BODY` 检查已声明端口。非打包数组按原维度生成 foreach，逐元素归并两个布尔标志，循环后只调用一次 `record`。旧 FIELDS 总数仍按元素累计。未声明且普通比较成功时跳过审计扫描。

| 计数 | 定义 |
|---|---|
| CHECKED | 已配对且 RM 检查位为 1 的次数，含失败 |
| MISSED | 已配对但检查位为 0 的次数加结算时 exp_q 长度 |
| REQUIRED | CHECKED + MISSED |
| UNKNOWN | 已检查且至少一个元素任一端含 X/Z 的次数 |
| DIFF | 已检查且至少一对元素四态不等的次数 |

计数器为 64 位无符号。待配对数只在报告时相加，不回写累计漏检。两次完成比较再留一笔 EXP 时结果为 3、2、1。额外 ACT 不提供期望。复位删除在途队列，已结算计数和首错保留。没有收到过事务的已注册键也输出零行数据，即五项计数均为零。RM 未投递或尚在 mailbox 中的事务不在此分母内，独立的输入义务推导属于 F06。

先处理队尾首错，再按通道和字段关联数组遍历顺序直接用 $display 逐行输出，避免 logger 前缀。每输出一条汇总就累加一次 COUNT。无声明不输出尾标。下面是两条记录中的一条漏检的示例。

```text
[SVUT_FIELD_V1] CH=ADD FIELD=carry_o REQUIRED=10 CHECKED=9 MISSED=1 UNKNOWN=0 DIFF=0
[SVUT_FIELD_V1] CH=ADD FIELD=result_o REQUIRED=10 CHECKED=10 MISSED=0 UNKNOWN=0 DIFF=0
[SVUT_FIELDS_END_V1] COUNT=2
```

## F03　部分漏检阻断通过

`record` 对未使能项只增加 missed_cnt 并返回失败，不把未检查的值计为差异或未知。即使值相等也失败。任一必检项失败使该笔 ok 清零。原零检查分支、匹配分支和失败分支互斥，多项错误只累加一次事务 mismatch。配置错误、剩余期望、额外实际输出、无比较以及 mismatch 非零都阻断正常报告通过。保留旧差异表与输入快照，允许用例据此追踪漏开的检查位。

## F04　四态未知值检查

明确启用的必检项对 EXP、ACT 分别执行 $isunknown，同时保留 !==。同 X 同 Z 均返回失败且 DIFF 为零，单侧未知与已知相对时两项都计数。一个数组不同位置可同时触发两项。未声明项沿用原虚比较，包括原有同 X 相等行为。旧差异表展示四态相等关系，同 X 可显示 OK，严格已知性由 UNKNOWN 事件与字段汇总体现。二态端口已丢失的信息不可恢复。自定义 typedef 使用同位宽四态向量位流转换输出十六进制，覆盖固定宽度 packed、unpacked 结构和定长数组，未扩展至动态容器。

## F05　计分板首错

`dut_txn.svut_cycle` 是 longint unsigned，默认全 1 表示无采样，零为有效周期。`copy_metadata` 传递该字段，copy、clone 因此保留周期。TXN 取 RM 克隆输入的 exp.txn_id，CYCLE 取 act.svut_cycle，由 monitor 写入采样 tick。二者以十进制输出，不用输出流水号或仿真时间替代。EXP、ACT 用无前缀十六进制，允许 x、z，混合未知位按 %0h 的半字节粒度表示。

```text
[SVUT_ISSUE_V1] KIND=SKIP CH=ADD TXN=17 CYCLE=42 FIELD=carry_o EXP=1 ACT=0
```

首次异常在 logger 熔断前发出，后续异常只更新计数及旧日志。先按实际配对顺序，再按输出、inout 及 foreach 元素遍历顺序定位。同一元素先判 SKIP，再判必检 UNKNOWN，再判 DIFF。数组机器行使用基础名和首个出错元素值，人读行给下标。全零检查且无可指向字段时用 SKIP 和占位符。队尾 MISSING 无实际周期，EXTRA 无输入编号。无法确定的字段、周期、通道或值用 `-`。VALID_X 属于独立观察者。不同组件及不同测试实例各自保留首错，未做跨组件时间排序。异常中止未到结算时可能没有尾标。
